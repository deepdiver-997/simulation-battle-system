// Effect 971: DB move 28226 carries [971:4,3,2; 693:2,150]. Keep both
// clauses. The source's 971 ticks are skill-effect nodes; only its attack
// damage reads 693's extra multiplier. A replay crosses both expiries.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kDrainEffect = 971;
constexpr int kAmpEffect = 693;
constexpr int kMove = 28226;
constexpr int kAttack = 10037;
constexpr int kAgility = 20017;
constexpr int kHeal = 20309;
constexpr int kOwnerHp = 1800;
constexpr int kFoeHp = 900;
constexpr int kDrain = kFoeHp / 3;
constexpr int kWindow = 4;
constexpr int kAmpWindow = 2;
constexpr int kAmp = 150;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAgility, kAttack, kAttack}, 200, 100, kOwnerHp);
    owner.hp() = kOwnerHp / 2 - 2 * kDrain;
    const auto foe = scenario::make_pet(2, "audit fixture", {kAttack, kAgility, kHeal, kAttack, kAttack}, 120, 100, kFoeHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 200, 100, kOwnerHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

struct Logic {
    EffectFn drain = nullptr;
    EffectFn amp = nullptr;
};

Logic check_carrier(const Skills& skill) {
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK_EQ(skill.id, kMove, "use the original DB carrier");
    CHECK(skill.must_hit, "the carrier is inherently sure-hit");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "only the core base-priority node is present outside the HIT clauses");
    CHECK(hit != branches.end(), "the carrier has a HIT branch");
    CHECK_EQ(hit->second.size(), 2u, "use both original HIT clauses");
    for (const auto& [result, nodes] : branches) {
        CHECK(result == SkillExecResult::HIT || nodes.empty(), "the carrier has no other effect clauses");
    }
    const auto& drain = hit->second[0].effect;
    const auto& amp = hit->second[1].effect;
    const auto original = [](const Effect& effect, int id, std::initializer_list<int> ints) {
        const auto& args = effect.args.owned_int_args;
        return effect.id == id && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
               !Skills::is_parsed_unit_effect(effect) && args.size() == ints.size() + 2 &&
               std::equal(ints.begin(), ints.end(), args.begin() + 2);
    };
    CHECK(original(drain, kDrainEffect, {4, 3, 2}), "the first DB clause is the original 971 payload");
    CHECK(original(amp, kAmpEffect, {2, 150}), "the second DB clause is the original 693 payload");
    return {drain.logic, amp.logic};
}

const ContinuousEffect* find_tick(const BattleContext& ctx, State timing, int id, bool active_only) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() != id || !node.isRoundEffect() || node.isActionOneShot()) continue;
        if (active_only && (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner])) continue;
        CHECK(!found, "the same source can have only one window per timing and owner");
        found = &node;
    }
    return found;
}

constexpr State kDrainTimings[]{State::BATTLE_FIRST_SKILL_EFFECT, State::BATTLE_SECOND_SKILL_EFFECT};
constexpr State kAmpTiming = State::BATTLE_ROUND_START;

void check_drain(const BattleContext& ctx, int start, Logic logic) {
    for (const auto timing : kDrainTimings) {
        const auto* node = find_tick(ctx, timing, kDrainEffect, true);
        CHECK(node, "the 971 skill-effect tick survives clone materialization at both timings");
        const auto& effect = *node->getEffect();
        CHECK(node->owner() == kOwner && node->getTriggerState() == timing && node->source_id_ == kDrainEffect &&
                  node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->getRegisteredRound() == start &&
                  node->getDurationRounds() == kWindow && node->valid_id_ == ctx.round_effect_valid_id[kOwner],
              "971 kept the timing, source, epoch and original window");
        CHECK((effect.logic == logic.drain && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
               effect.args.owned_int_args == std::vector{kOwner, kFoe, 3, 2} &&
               effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{4}),
              "both ticks use the registered 971 function and an owned payload");
    }
}

void check_amp(const BattleContext& ctx, int start, Logic logic) {
    const auto* node = find_tick(ctx, kAmpTiming, kAmpEffect, true);
    CHECK(node && node->getRegisteredRound() == start && node->getDurationRounds() == kAmpWindow &&
              node->owner() == kOwner && node->source_id_ == kAmpEffect && node->scope_ == EffectScope::ON_STAGE && !node->once_,
          "the actual 693 clause remains a separate live ROUND_START window");
    const auto& effect = *node->getEffect();
    CHECK((effect.logic == logic.amp && EffectFactory::is_clone_audited(effect) &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe, kAmp}), "the retained 693 tick has its own payload");
}

void check_no_drain(const BattleContext& ctx, bool removed) {
    for (const auto timing : kDrainTimings) {
        CHECK(!find_tick(ctx, timing, kDrainEffect, !removed), "neither 971 timing can still tick");
    }
}

int hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].hp();
}

int check_ticks(const BattleContext& ctx, std::size_t begin, int expected_drain, int expected_heal) {
    int fixed_hits = 0;
    int heals = 0;
    int red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type == EventType::EVENT_TAKE_DAMAGE && event.actor == kOwner && event.target == kFoe) {
                if (event.damage_kind == static_cast<int>(DamageKind::FIXED)) {
                    ++fixed_hits;
                    CHECK_EQ(event.amount, expected_drain, "971 lands its own exact fixed drain");
                } else if (event.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                    red += event.amount;
                }
            }
            if (event.type == EventType::EVENT_HEAL_RESTORED && event.target == kOwner) {
                ++heals;
                CHECK_EQ(event.amount, expected_heal, "971 heals by the actual drained amount");
            }
        }
    }
    CHECK_EQ(fixed_hits, expected_drain > 0 ? 1 : 0, "only the matching action timing drains once");
    CHECK_EQ(heals, expected_heal > 0 ? 1 : 0, "only a real drain replenished caster HP");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], expected_heal, "caster HP ledger agrees with the 971 event");
    return red;
}

void first_cast(Source& battle) {
    auto& ctx = battle.context();
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int cast_round = ctx.roundCount;
    const auto logic = check_carrier(ctx.getPet(kOwner).skills[0]);
    check_native(ctx.getPet(kFoe).skills[2], 43, {3});
    const auto begin = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill, 2);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "fixture cast moved first");
    CHECK_EQ(check_ticks(ctx, begin, 2 * kDrain, 2 * kDrain), 0, "below half HP, the cast's own skill timing drained twice the base with no red damage");
    CHECK_EQ(hp(ctx, kOwner), kOwnerHp / 2, "the doubled drain brought the caster exactly to half HP");
    CHECK_EQ(hp(ctx, kFoe), kFoeHp - kDrain, "the foe recovered one fraction after the doubled drain");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the full carrier spent PP once");
    check_drain(ctx, cast_round, logic);
    check_amp(ctx, cast_round, logic);
}

void test_window() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    auto& ctx = mother.context();
    const int start = ctx.roundCount;
    first_cast(mother);
    first_cast(direct);
    const auto logic = check_carrier(ctx.getPet(kOwner).skills[0]);
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "direct play reached the full mixed-carrier decision");
    auto fork = mother.clone();
    auto& replay = fork->context();
    check_drain(replay, start, logic);
    check_amp(replay, start, logic);
    parked.matches(replay, "post-cast clone retained both active windows");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "the sibling really switched");
    check_no_drain(switched, true);
    CHECK(!find_tick(switched, kAmpTiming, kAmpEffect, false), "switching removed only this branch's 693 node");
    parked.matches(ctx, "the sibling's switch never reached the mother");
    parked.matches(replay, "the sibling's switch never reached the replay fork");
    const Checkpoint switched_checkpoint(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(ctx, "the mother retained its decision and both active effects");
        switched_checkpoint.matches(switched, "the switched sibling remained independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed replay through both windows");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "all anomaly timer slots agree");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner],
                 "the caster's actual heal ledger agrees with direct play");
        CHECK_EQ(replay.ws.damage_add_extra_mul[kOwner][0], direct.context().ws.damage_add_extra_mul[kOwner][0],
                 "the extra multiplier agrees with direct play");
    };

    int foe_hp = hp(replay, kFoe);
    auto begin = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    const int red = check_ticks(replay, begin, kDrain, kDrain);
    const int base = replay.ws.guard_detect_damage[kFoe];
    CHECK(base > 0 && red == base * (100 + kAmp) / 100, "693 multiplied red independently of the fixed drain");
    CHECK_EQ(hp(replay, kFoe), foe_hp - kDrain - red, "both damage segments landed and were accounted for separately");
    CHECK_EQ(hp(replay, kOwner), kOwnerHp / 2 + kDrain, "exactly half HP did not double the drain");
    CHECK_EQ(replay.ability_levels[kFoe][kSpeed], 2, "the foe is now faster after a real Agility cast");
    CHECK(!find_tick(replay, kAmpTiming, kAmpEffect, true), "693 expires before the 971 window");

    begin = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill, 2);
    fresh_decision(replay);
    CHECK_EQ(check_ticks(replay, begin, 0, 0), 0, "skipping produced no drain even with a live window");
    check_drain(replay, start, logic);
    CHECK_EQ(replay.ws.damage_add_extra_mul[kOwner][0], 0, "693's input reset after expiry");

    foe_hp = hp(replay, kFoe);
    begin = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill, 2);
    both(kFoe, Action::SelectSkill, 2);
    fresh_decision(replay);
    CHECK(replay.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2, "971 also ran when the owner moved second");
    CHECK_EQ(check_ticks(replay, begin, kDrain, kDrain), 0, "the late attribute skill drained once, without red damage");
    CHECK_EQ(hp(replay, kFoe), std::min(kFoeHp, foe_hp + kDrain) - kDrain, "the second-position drain followed the foe's heal");
    CHECK_EQ(hp(replay, kOwner), kOwnerHp / 2 + 2 * kDrain, "both live follow-up hits healed the cloned owner");
    CHECK_EQ(replay.roundCount, start + kWindow, "the fork reached the original expiry decision");
    check_no_drain(replay, false);

    begin = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill, 2);
    both(kFoe, Action::SelectSkill, 2);
    fresh_decision(replay);
    CHECK_EQ(check_ticks(replay, begin, 0, 0), 0, "using another skill after expiry did not drain");
    check_no_drain(replay, true);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
