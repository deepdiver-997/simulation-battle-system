// Effect 532: real DB move 22711 carries only [532] with args [5,5].
// Preserve the full carrier. Cast before forking; replay with the same seed
// through both action orders and expiry. Equal damage means actual HP restored.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 532;
constexpr int kMove = 22711;
constexpr int kSwordsDance = 20010;
constexpr int kAgility = 20017;
constexpr int kAttack = 10037;
constexpr int kRounds = 5;
constexpr int kDenom = 5;
constexpr int kOwnerMax = 1000;
constexpr int kOwnerInitial = 550;
constexpr int kFoeMax = 3000;
constexpr int kBaseHeal = kOwnerMax / kDenom;
constexpr int kClampedHeal = kOwnerMax - kOwnerInitial - 2 * kBaseHeal;
constexpr unsigned kSeed = 1234u;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION;
constexpr State kSecond = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot, 2> fixture() {
    auto caster = scenario::make_pet(1, "audit fixture", {kMove, kSwordsDance, kAttack, kAttack, kAttack},
                                     200, 100, kOwnerMax);
    caster.hp() = kOwnerInitial;
    const auto foe = scenario::make_pet(2, "audit fixture", {kAgility, kAttack, kAttack, kAttack, kAttack},
                                         120, 100, kFoeMax);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                             200, 100, kOwnerMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 &&
              skill.must_hit && skill.priority == 0 && skill.maxPP == 10,
          "use the unchanged DB carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "22711 has no companion selection or carry clause beyond base priority");
    for (const auto& [result, nodes] : skill.effectBranches()) {
        CHECK(result == SkillExecResult::HIT || nodes.empty(), "22711 has no other effect branch");
    }
    return check_native(skill, kEffect, {kRounds, kDenom}).logic;
}

enum class Window { Live, Inactive, Removed };

void check_ticks(const BattleContext& ctx, int start, EffectFn cast, Window window) {
    for (const State timing : {kFirst, kSecond}) {
        const char* name = timing == kFirst ? "FIRST_AFTER_ACTION" : "SECOND_AFTER_ACTION";
        int live = 0;
        for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
            (void)key;
            if (node.getEffectId() != kEffect) continue;
            CHECK(window != Window::Removed, name << ": 532 tick survived cleanup");
            if (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
            ++live;
            CHECK(node.isRoundEffect() && !node.isActionOneShot() && !node.once_ &&
                      node.owner() == kOwner && node.source_id_ == kEffect && node.getTriggerState() == timing &&
                      node.scope_ == EffectScope::ON_STAGE && node.getRegisteredRound() == start &&
                      node.getDurationRounds() == kRounds, name << ": preserve the original 532 window");
            const auto& effect = *node.getEffect();
            CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
                   effect.args.owned_int_args == std::vector{kOwner, kFoe, kDenom} &&
                   effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{3}),
                  name << ": 532 tick shares the audited cast function and its own three-int tag");
        }
        // MUT(skills_effects): losing either live node on materialization fails here,
        // before the generic checkpoint comparison or further FSM input.
        CHECK_EQ(live, window == Window::Live ? 1 : 0, name << ": expected live 532 node in skills_effects");
    }
}

void check_display(const Checkpoint& snapshot) {
    const auto& buckets = snapshot.state.at("skillEffects");
    for (const State timing : {kFirst, kSecond}) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p" + std::to_string(kOwner);
        CHECK(buckets.contains(key), "fullstate exposes each live 532 timing");
        const auto& entries = buckets.at(key).at("effects");
        CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
            return entry.at("effectId") == kEffect && entry.at("sourceId") == kEffect &&
                   entry.at("isRoundEffect") == true && entry.at("isExpired") == false &&
                   entry.at("invalidated") == false && entry.at("duration") == kRounds;
        }), "fullstate exposes the original live window by effect and source ID");
    }
}

int hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].hp();
}

struct BeforeRound {
    std::size_t begin;
    int owner_hp;
    int foe_hp;

    explicit BeforeRound(const BattleContext& ctx)
        : begin(ctx.tape_.samples().size()), owner_hp(hp(ctx, kOwner)), foe_hp(hp(ctx, kFoe)) {}
};

void check_round(const BattleContext& ctx, BeforeRound before, int skill_id, int amount,
                 State timing, bool foe_attacked = false) {
    int skills = 0, heals = 0, pink_hits = 0, red_hits = 0, red = 0;
    for (std::size_t i = before.begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type == EventType::EVENT_SKILL_USED && event.actor == kOwner) {
                CHECK_EQ(event.skill_id, skill_id, "the caster used the actual selected DB skill");
                ++skills;
            } else if (event.type == EventType::EVENT_HEAL_RESTORED && event.target == kOwner) {
                CHECK_EQ(event.amount, amount, "532 records actual HP restored");
                CHECK_EQ(event.state, static_cast<int>(timing), "heal landed at the caster's AFTER_ACTION");
                ++heals;
            } else if (event.type == EventType::EVENT_TAKE_DAMAGE && event.actor == kOwner && event.target == kFoe) {
                CHECK_EQ(event.damage_kind, static_cast<int>(DamageKind::PERCENT_VALUE), "532 stays in the specified-value percent tier");
                CHECK_EQ(event.amount, amount, "foe lost the actual heal amount, not the nominal heal or a percent of foe HP");
                CHECK_EQ(event.state, static_cast<int>(timing), "percent damage landed at the same AFTER_ACTION");
                ++pink_hits;
            } else if (event.type == EventType::EVENT_TAKE_DAMAGE && event.actor == kFoe && event.target == kOwner) {
                CHECK_EQ(event.damage_kind, static_cast<int>(DamageKind::NORMAL), "only the foe's expiry probe is a red hit");
                CHECK_EQ(event.state, static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE), "the probe opens a deficit before the caster acts");
                red += event.amount;
                ++red_hits;
            }
        }
    }
    CHECK_EQ(skills, skill_id > 0 ? 1 : 0, "a skip must not produce a caster skill event");
    CHECK_EQ(heals, amount > 0 ? 1 : 0, "532 heals exactly once when it restores HP");
    CHECK_EQ(pink_hits, heals, "532 makes one equal pink hit per real heal, otherwise none");
    CHECK_EQ(red_hits, foe_attacked ? 1 : 0, "only the chosen expiry probe can damage the caster");
    CHECK_EQ(red > 0, foe_attacked, "the expiry probe must leave a real HP deficit");
    CHECK_EQ(hp(ctx, kOwner), before.owner_hp - red + amount, "caster HP matches actual red damage and heal");
    CHECK_EQ(hp(ctx, kFoe), before.foe_hp - amount, "foe HP matches actual percent damage");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], amount, "the heal ledger agrees with the observed restoration");
}

EffectFn cast_window(Source& source) {
    auto& ctx = source.context();
    const auto& skill = ctx.getPet(kOwner).skills[0];
    const auto cast = check_carrier(skill);
    const int pp = skill.pp;
    const int start = ctx.roundCount;
    const BeforeRound before(ctx);
    CHECK_EQ(before.owner_hp, kOwnerInitial, "the initial deficit permits a full nominal heal");
    CHECK_EQ(before.foe_hp, kFoeMax, "the foe starts at full health");
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the unmodified carrier spent one PP");
    check_round(ctx, before, kMove, kBaseHeal, kFirst);
    check_ticks(ctx, start, cast, Window::Live);
    return cast;
}

void test_window() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto cast = cast_window(mother);
    CHECK(cast_window(direct) == cast, "the independent battle cast the same audited function");
    const Checkpoint parked(root);
    check_display(parked);
    parked.matches(direct.context(), "independent battle reached the same live decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ticks(replay, start, cast, Window::Live);
    parked.matches(replay, "post-cast fork inherited the two live ticks");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling switched to its reserve");
    check_ticks(switched, start, cast, Window::Removed);
    parked.matches(root, "the sibling did not clear the mother's windows");
    parked.matches(replay, "the sibling did not clear the other fork's windows");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot) {
        const Checkpoint direct_before(direct.context());
        submit(*fork, side, action, slot);
        direct_before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(root, "fork input did not advance the mother");
        sibling_parked.matches(switched, "fork input did not advance the switched sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same seed and input after forking the live window");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "heal ledgers agree");
    };
    const auto follow = [&](Action action, int foe_slot, int amount, State timing, bool foe_attacked = false) {
        const int round = replay.roundCount;
        const BeforeRound before(replay);
        both(kOwner, action, action == Action::SelectSkill ? 1 : 0);
        both(kFoe, Action::SelectSkill, foe_slot);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, round + 1, "a real round advanced in both battles");
        check_round(replay, before, action == Action::SelectSkill ? kSwordsDance : -1, amount, timing, foe_attacked);
    };

    follow(Action::SelectSkill, 0, kBaseHeal, kFirst); // Foe gains speed via Agility.
    CHECK(hp(replay, kOwner) < kOwnerMax, "the skip probe still has missing HP");
    follow(Action::Skip, 0, 0, kSecond);
    check_ticks(replay, start, cast, Window::Live);
    follow(Action::SelectSkill, 0, kClampedHeal, kSecond); // Only 50 HP missing; not 200.
    CHECK_EQ(hp(replay, kOwner), kOwnerMax, "the clamped heal filled the remaining deficit");
    check_ticks(replay, start, cast, Window::Live);
    follow(Action::SelectSkill, 0, 0, kSecond); // Full HP while the effect is still active.
    CHECK_EQ(replay.roundCount, start + kRounds, "the fork reached the original expiry round");
    check_ticks(replay, start, cast, Window::Inactive);
    follow(Action::SelectSkill, 1, 0, kSecond, true); // Real foe attack before another caster skill.
    check_ticks(replay, start, cast, Window::Removed);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
