// Effect 77: real DB move 20606, sole [77:5,100]. round_window.cpp
// registers FIRST/SECOND_SKILL_EFFECT ticks, so the casting round can heal.
// A skipped action never reaches the bucket; a real miss still reaches it.
// Audit the original timings, heal amount, and expiry after cloning the window.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 77;
constexpr int kMove = 20606;
constexpr int kAttack = 10037;
constexpr int kSwordsDance = 20010;
constexpr int kAgility = 20017;
constexpr int kMissProbe = 11041; // Unmodified 70% accuracy, not sure-hit, no effects.
constexpr int kAccuracy = 70;
constexpr int kRounds = 5;
constexpr int kAmount = 100;
constexpr int kOwnerMax = 1200;
constexpr int kInitialHp = 875;
constexpr int kFoeMax = 2400;
constexpr unsigned kSeed = 14u; // First draw % 100 is 98; no earlier action needs a draw.
constexpr State kFirst = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr State kSecond = State::BATTLE_SECOND_SKILL_EFFECT;

std::array<SeerRobot, 2> fixture() {
    auto caster = scenario::make_pet(1, "audit caster", {kMove, kSwordsDance, kMissProbe, kAttack, kAttack},
                                     200, 80, kOwnerMax);
    caster.hp() = kInitialHp;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                           150, 80, kOwnerMax);
    const auto foe = scenario::make_pet(3, "audit foe", {kAgility, kAttack, kAttack, kAttack, kAttack},
                                       120, 80, kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 &&
              skill.must_hit && skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 5,
          "use the original sure-hit DB carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "only base priority exists outside 77's HIT clause");
    const auto& cast = check_native(skill, kEffect, {kRounds, kAmount});
    CHECK(skill.effectBranches().size() == 1 && cast.left_round == 0 &&
              cast.logic == EffectFactory::getInstance().getEffect(kEffect).logic &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == kFirst,
          "the exact DB cast payload uses the registered one-shot 77 function");
    return cast.logic;
}

enum class Window { Live, Inactive, Removed };

void check_ticks(const BattleContext& ctx, int start, EffectFn cast, Window window) {
    for (const auto timing : {kFirst, kSecond}) {
        int live = 0;
        for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
            (void)key;
            if (node.getEffectId() != kEffect || !node.isRoundEffect() || node.isActionOneShot()) continue;
            CHECK(window != Window::Removed, "77's round nodes must not survive stage cleanup");
            if (node.valid_id_ != ctx.round_effect_valid_id[kOwner] || node.isExpired(ctx.roundCount)) continue;
            ++live;
            CHECK(node.getTriggerState() == timing && node.owner() == kOwner && node.source_id_ == kEffect &&
                      node.scope_ == EffectScope::ON_STAGE && !node.once_ &&
                      node.getRegisteredRound() == start && node.getDurationRounds() == kRounds,
                  "77 preserves its original window, scope and trigger metadata");
            const auto& e = *node.getEffect();
            CHECK((e.logic == cast && EffectFactory::is_clone_audited(e) && !e.args.extra &&
                   e.args.owned_int_args == std::vector{kOwner, kFoe, kAmount} &&
                   e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
                  "77 ticks use the registered cast function and a distinct three-integer owned slice");
        }
        // MUT(skills_effects): this check runs immediately after materialization.
        CHECK_EQ(live, window == Window::Live ? 1 : 0, "77 live SKILL_EFFECT node survived skills_effects cloning");
    }
}

void check_display(const Checkpoint& checkpoint) {
    const auto& buckets = checkpoint.state.at("skillEffects");
    for (const auto timing : {kFirst, kSecond}) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
        CHECK(buckets.contains(key), "fullstate exposes both skill timings");
        const auto& entries = buckets.at(key).at("effects");
        CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& e) {
            return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("duration") == kRounds &&
                   e.at("isRoundEffect") == true && e.at("isExpired") == false && e.at("invalidated") == false;
        }), "fullstate exposes each original live 77 window by effect and source ID");
    }
}

struct BeforeRound {
    int round;
    int owner_hp;
    int foe_hp;
    std::size_t from;
    explicit BeforeRound(const BattleContext& ctx)
        : round(ctx.roundCount), owner_hp(active(ctx, kOwner).hp()), foe_hp(active(ctx, kFoe).hp()),
          from(ctx.tape_.samples().size()) {}
};

void check_round(const BattleContext& ctx, const BeforeRound& before, int skill, State timing, int heal,
                 bool foe_attacks = false) {
    fresh_decision(ctx);
    int heals = 0, selected = 0, misses = 0, foe_hits = 0, taken = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner) {
                CHECK_EQ(e.skill_id, skill, "the caster used the selected DB skill");
                ++selected;
            }
            if (e.type == EventType::EVENT_SKILL_INVALID && e.actor == kOwner) ++misses;
            if (e.type == EventType::EVENT_HEAL_RESTORED) {
                CHECK(e.target == kOwner && e.amount == heal && e.state == static_cast<int>(timing),
                      "77 records actual restoration at the matching skill timing");
                ++heals;
            }
            if (e.type == EventType::EVENT_TAKE_DAMAGE) {
                CHECK(foe_attacks && e.actor == kFoe && e.target == kOwner &&
                          e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                          e.state == static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE) && e.amount > 0,
                      "only the foe can open an HP deficit in the expiry probe");
                ++foe_hits;
                taken += e.amount;
            }
        }
    }
    CHECK_EQ(ctx.roundCount, before.round + 1, "one real FSM round completed");
    CHECK_EQ(selected, skill > 0 ? 1 : 0, "skip does not execute a skill");
    CHECK_EQ(misses, skill == kMissProbe ? 1 : 0, "the unchanged low-accuracy probe really missed");
    CHECK_EQ(heals, heal > 0 ? 1 : 0, "77 restores HP only once per eligible action");
    CHECK_EQ(foe_hits, foe_attacks ? 1 : 0, "the expiry probe is not a full-HP no-op");
    CHECK_EQ(active(ctx, kOwner).hp(), before.owner_hp - taken + heal, "exact caster HP accounting");
    CHECK_EQ(active(ctx, kFoe).hp(), before.foe_hp, "77 does not produce damage to the target");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], heal, "workspace holds actual gain, including clamping");
}

EffectFn first_cast(Source& battle) {
    auto& ctx = battle.context();
    const auto cast = check_carrier(ctx.getPet(kOwner).skills[0]);
    const BeforeRound before(ctx);
    CHECK_EQ(before.owner_hp, kInitialHp, "the initial deficit permits the full fixed heal");
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    check_round(ctx, before, kMove, kFirst, kAmount);
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, 4, "the original cast spent exactly one PP");
    check_ticks(ctx, before.round, cast, Window::Live);
    return cast;
}

void test_fixed_round_heal() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto cast = first_cast(mother);
    CHECK(first_cast(direct) == cast, "independent direct play cast the same audited function");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent direct play reached the live 77 decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ticks(replay, start, cast, Window::Live);
    const Checkpoint cloned(replay);
    check_display(cloned);
    parked.matches(replay, "the clone retains both live skill timing nodes");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kOwner], 1, "only the sibling switched pets");
    check_ticks(swapped, start, cast, Window::Removed);
    CHECK_EQ(swapped.seerRobot[kOwner].elfPets[0].hp(), kInitialHp + kAmount, "the benched caster kept its actual healed HP");
    CHECK_EQ(active(swapped, kOwner).hp(), kOwnerMax, "the reserve retained its own HP");
    parked.matches(root, "sibling's switch did not change the mother");
    parked.matches(replay, "sibling's switch did not invalidate the replay fork");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input does not advance direct play");
        parked.matches(root, "fork input does not advance the parked source");
        CHECK_EQ(root.ws.last_heal_amount[kOwner], kAmount, "the source keeps its original actual heal ledger");
        switched.matches(swapped, "fork input does not advance the switched sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "matched real inputs and seed through the 77 window");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "the heal ledgers agree");
    };

    BeforeRound before(replay);
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill, 0); // Foe's Agility flips the order from the next round.
    check_round(replay, before, kSwordsDance, kFirst, kAmount);
    CHECK_EQ(replay.ws.preemptive_right, PreemptiveRight::SEER_ROBOT_1, "the first replay exercised FIRST_SKILL_EFFECT");

    before = BeforeRound(replay);
    CHECK(before.owner_hp + kAmount < kOwnerMax, "skip has a deficit large enough to observe an erroneous tick");
    both(kOwner, Action::Skip);
    both(kFoe, Action::Skip);
    check_round(replay, before, -1, kSecond, 0);
    check_ticks(replay, start, cast, Window::Live);

    before = BeforeRound(replay);
    const auto& miss = active(replay, kOwner).skills[2];
    CHECK(miss.id == kMissProbe && miss.accuracy == kAccuracy && !miss.must_hit && miss.effectBranches().empty(),
          "use the original non-sure-hit DB attack as a real miss probe");
    auto oracle = replay.rng();
    CHECK(oracle.next() % 100 >= kAccuracy, "the seed must produce a miss without manipulating the live RNG");
    both(kOwner, Action::SelectSkill, 2);
    both(kFoe, Action::SelectSkill, 0);
    check_round(replay, before, kMissProbe, kSecond, kAmount);
    CHECK_EQ(replay.ws.preemptive_right, PreemptiveRight::SEER_ROBOT_2, "the miss still reaches SECOND_SKILL_EFFECT");
    CHECK_EQ(replay.rng().draw_count(), oracle.draw_count(), "the miss consumed only its real accuracy roll");
    CHECK_EQ(replay.rng().state(), oracle.state(), "the miss advanced the actual battle stream once");

    before = BeforeRound(replay);
    const int capped = kOwnerMax - before.owner_hp;
    CHECK(capped > 0 && capped < kAmount, "the last live round has a smaller deficit than 100");
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill, 0);
    check_round(replay, before, kSwordsDance, kSecond, capped);
    CHECK_EQ(replay.roundCount, start + kRounds, "the original window reached its exclusive end round");
    check_ticks(replay, start, cast, Window::Inactive);

    before = BeforeRound(replay);
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill, 1);
    check_round(replay, before, kSwordsDance, kSecond, 0, true);
    fresh_decision(direct.context());
    CHECK_EQ(active(replay, kOwner).skills[0].pp, 4, "no replay round recast the window carrier");
    check_ticks(replay, start, cast, Window::Removed);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_fixed_round_heal();
}
