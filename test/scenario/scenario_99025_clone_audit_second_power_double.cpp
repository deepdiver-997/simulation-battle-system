// Effect 30: DB move 11492 (sole [30], no args, power 90). Mirror the
// action-order test for 40 (scenario_99014): the caster starts slower, then
// uses real Agility to become faster. Fork at the post-hit decision.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 30;
constexpr int kMove = 11492;
constexpr int kBasic = 10037;
constexpr int kAgility = 20017;
constexpr int kPower = 90;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr State kFirstDamage = State::BATTLE_FIRST_ATTACK_DAMAGE;
constexpr State kSecondDamage = State::BATTLE_SECOND_ATTACK_DAMAGE;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit fixture", {kMove, kAgility, kBasic, kBasic, kBasic},
                                           120, 100, 4000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic},
                                        200, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.power == kPower &&
              !skill.must_hit && skill.accuracy == 100 && skill.maxPP == 15 && skill.priority == 0,
          "use original 11492, including its accuracy rather than a must-hit override");
    (void)check_native(skill, kEffect, {});
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "11492 retains only base priority outside its native HIT clause");
    for (const auto& [result, nodes] : skill.effectBranches()) {
        CHECK(result == SkillExecResult::HIT || nodes.empty(), "11492 has no extra branch");
    }
}

void check_power(const BattleContext& ctx, int expected) {
    const auto& view = ctx.ws.skill_power_view[kCaster];
    CHECK_EQ(view.value, expected, "ws retains the resolved 30 power at this decision");
    CHECK(!view.rewritten, "redamage consumed the rewrite flag without discarding effective power");
}

void check_workspace(const BattleContext& expected, const BattleContext& actual) {
    for (int side = 0; side < 2; ++side) {
        CHECK_EQ(actual.ws.skill_power_view[side].value, expected.ws.skill_power_view[side].value,
                 "both power views agree with direct play");
        CHECK_EQ(actual.ws.skill_power_view[side].rewritten, expected.ws.skill_power_view[side].rewritten,
                 "both rewrite flags agree with direct play");
        CHECK_EQ(actual.ws.raw_attack_damage[side], expected.ws.raw_attack_damage[side],
                 "both raw red damage ledgers agree with direct play");
    }
}

int hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].hp();
}

int check_damage(const BattleContext& ctx, std::size_t begin, int foe_hp, State timing) {
    const int amount = foe_hp - hp(ctx, kFoe);
    CHECK(amount > 0, "11492 landed a real hit");
    CHECK_EQ(ctx.ws.raw_attack_damage[kCaster], amount, "unmodified HP loss equals the recalculated raw red ledger");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& event) {
        if (event.type != EventType::EVENT_TAKE_DAMAGE || event.actor != kCaster || event.target != kFoe) return false;
        CHECK_EQ(event.damage_kind, static_cast<int>(DamageKind::NORMAL), "30 alters red damage, not an extra segment");
        CHECK_EQ(event.state, static_cast<int>(timing), "red event proves the caster's actual execution order");
        CHECK_EQ(event.amount, amount, "one hit accounts for all target HP loss");
        return true;
    }), 1, "the chosen carrier produced exactly one red hit");
    return amount;
}

int open(Source& battle) {
    auto& ctx = battle.context();
    check_carrier(ctx.getPet(kCaster).skills[0]);
    check_native(ctx.getPet(kCaster).skills[1], 4, {kSpeed, 100, 2});
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    const int foe_hp = hp(ctx, kFoe);
    const auto begin = ctx.tape_.samples().size();
    submit(battle, kCaster, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2, "the caster starts as the second mover");
    check_power(ctx, 2 * kPower);
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 1, "the actual late attack spent PP");
    return check_damage(ctx, begin, foe_hp, kSecondDamage);
}

void test_second_power() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int pp = root.seerRobot[kCaster].elfPets[0].skills[0].pp;
    const int amplified = open(mother);
    CHECK_EQ(open(direct), amplified, "independent same-seed opening hit agrees with the source");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct decision after the true late hit");

    // MUT: skip BattleCloneFieldOrdinal::ws on this materialization only.
    // check_power must fail before generic comparison or any round reset.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_power(replay, 2 * kPower);
    check_workspace(root, replay);
    parked.matches(replay, "the post-hit clone retained 180, the consumed flag, and the red ledger");

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(root, "fork input did not advance the mother");
        check_power(root, 2 * kPower);
        CHECK_EQ(root.ws.raw_attack_damage[kCaster], amplified, "fork reset cannot clear the mother's red ledger");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed direct and cloned FSMs agree");
        check_workspace(direct.context(), replay);
    };
    const int clone_round = replay.roundCount;
    const auto attack = [&](int power, State timing) {
        const auto begin = replay.tape_.samples().size();
        const int foe_hp = hp(replay, kFoe);
        both(kCaster, Action::SelectSkill);
        both(kFoe, Action::SelectSkill);
        fresh_decision(replay);
        check_power(replay, power);
        CHECK(replay.ws.preemptive_right == (timing == kFirstDamage ? PreemptiveRight::SEER_ROBOT_1
                                                                  : PreemptiveRight::SEER_ROBOT_2),
              "the same attacks have the expected first mover");
        return check_damage(replay, begin, foe_hp, timing);
    };
    const int late_damage = attack(2 * kPower, kSecondDamage);

    const int foe_hp = hp(replay, kFoe);
    both(kCaster, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    CHECK_EQ(replay.ability_levels[kCaster][kSpeed], 2, "real Agility reverses the speed ordering next round");
    CHECK_EQ(hp(replay, kFoe), foe_hp, "Agility itself dealt no damage");

    const int early_damage = attack(kPower, kFirstDamage);
    CHECK(late_damage > early_damage && amplified > early_damage, "both 180-power red hits exceed the 90-power first hit");
    CHECK_EQ(replay.roundCount, clone_round + 3, "three full rounds completed after the fork");
    CHECK_EQ(replay.seerRobot[kCaster].elfPets[0].skills[0].pp, pp - 3, "exactly three carrier uses spent PP");

    const auto begin = replay.tape_.samples().size();
    both(kCaster, Action::Skip);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_power(replay, -1);
    CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
          "the no-cast round preserved the same exact anomaly slots");
    CHECK_EQ(count_events(replay, begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_TAKE_DAMAGE;
    }), 0, "the reset round deals no damage");
    CHECK_EQ(replay.seerRobot[kCaster].elfPets[0].skills[0].pp, pp - 3, "reset does not consume carrier PP");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_second_power();
}
