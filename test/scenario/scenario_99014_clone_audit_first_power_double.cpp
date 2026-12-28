// Effect 40: DB move 18312 (sole [40], power 130). See scenario_068 F1
// for the first/second distinction and scenario_075 D for the raw ledger.
// Clone while the consumed power rewrite is still visible, then use an actual
// Agility cast to change the order of the same two attacks on replay.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kMove = 18312;
constexpr int kBasic = 10001;
constexpr int kAgility = 20017;
constexpr int kPower = 130;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 4000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kAgility, kBasic, kBasic, kBasic}, 120, 100, 4000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 300, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

void check_power(const BattleContext& ctx, int expected) {
    const auto& view = ctx.ws.skill_power_view[kCaster];
    CHECK_EQ(view.value, expected, "the skill power view retains the resolved 40 value at the decision");
    CHECK(!view.rewritten, "damage recalculation consumed the rewrite flag without erasing the value");
}

int check_damage(const BattleContext& ctx, std::size_t begin, int foe_hp) {
    const int amount = foe_hp - ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp();
    CHECK(amount > 0, "the real hit reduced target HP");
    CHECK_EQ(ctx.ws.raw_attack_damage[kCaster], amount, "the raw ledger used the final power before unmodified red damage landed");
    CHECK_EQ(count_events(ctx, begin, [amount](const BattleEvent& event) {
        return event.type == EventType::EVENT_TAKE_DAMAGE && event.actor == kCaster && event.target == kFoe &&
               event.damage_kind == static_cast<int>(DamageKind::NORMAL) && event.amount == amount;
    }), 1, "the red event accounts for all HP lost to 40's carrier");
    return amount;
}

void check_workspace(const BattleContext& expected, const BattleContext& actual) {
    for (int side = 0; side < 2; ++side) {
        CHECK_EQ(actual.ws.skill_power_view[side].value, expected.ws.skill_power_view[side].value,
                 "both power views agree with direct play");
        CHECK_EQ(actual.ws.skill_power_view[side].rewritten, expected.ws.skill_power_view[side].rewritten,
                 "both rewrite flags agree with direct play");
        CHECK_EQ(actual.ws.raw_attack_damage[side], expected.ws.raw_attack_damage[side],
                 "both raw damage ledger entries agree with direct play");
    }
    CHECK(actual.abnormal_status_end_round == expected.abnormal_status_end_round, "all anomaly timer slots agree");
}

int first_cast(Source& battle) {
    auto& ctx = battle.context();
    const auto& move = ctx.getPet(kCaster).skills[0];
    check_native(move, 40, {});
    check_native(ctx.getPet(kFoe).skills[1], 4, {kSpeed, 100, 2});
    CHECK(move.power == kPower && move.must_hit, "use the original DB power and hit semantics");
    const int pp = move.pp;
    const int hp = ctx.getPet(kFoe).hp();
    const auto begin = ctx.tape_.samples().size();
    submit(battle, kCaster, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    check_power(ctx, 2 * kPower);
    CHECK_EQ(move.pp, pp - 1, "the real first-moving attack spent PP");
    return check_damage(ctx, begin, hp);
}

void test_first_power() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    auto& ctx = mother.context();
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    const int fast_damage = first_cast(mother);
    CHECK_EQ(first_cast(direct), fast_damage, "the same-seed direct battle reached the amplified hit");
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "direct decision after the amplified hit");
    auto fork = mother.clone();
    check_power(fork->context(), 2 * kPower);
    check_workspace(ctx, fork->context());
    parked.matches(fork->context(), "clone of the live post-hit workspace");

    auto sibling = mother.clone();
    submit(*sibling, kCaster, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kFoe], 1, "only the sibling switched");
    check_power(switched, -1);
    parked.matches(ctx, "the fork's switch did not reach the mother");
    parked.matches(fork->context(), "the sibling did not advance the replay fork");
    check_workspace(ctx, fork->context());
    check_power(ctx, 2 * kPower);
    const Checkpoint switched_checkpoint(switched);

    auto& replay = fork->context();
    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "advancing the fork cannot advance direct play");
        parked.matches(ctx, "the source stayed at the original decision");
        switched_checkpoint.matches(switched, "the divergent sibling stayed parked");
        check_power(ctx, 2 * kPower);
        check_power(switched, -1);
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed replay through the action-order change");
        check_workspace(direct.context(), replay);
    };
    const int clone_round = replay.roundCount;
    int hp = replay.getPet(kFoe).hp();
    auto begin = replay.tape_.samples().size();
    both(kCaster, Action::SelectSkill);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    check_power(replay, 2 * kPower);
    check_damage(replay, begin, hp);
    CHECK_EQ(replay.ability_levels[kFoe][kSpeed], 2, "real Agility made the foe faster for the next turn");

    hp = replay.getPet(kFoe).hp();
    begin = replay.tape_.samples().size();
    both(kCaster, Action::SelectSkill);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    check_power(replay, kPower);
    CHECK(fast_damage > check_damage(replay, begin, hp), "the same attack dealt more damage when first");
    CHECK_EQ(replay.roundCount, clone_round + 2, "both complete replay rounds advanced from the clone point");
    CHECK_EQ(replay.getPet(kCaster).skills[0].pp, pp - 3, "each of the three 40 casts spent PP");

    both(kCaster, Action::Skip);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_power(replay, -1);
    CHECK_EQ(replay.getPet(kCaster).skills[0].pp, pp - 3, "the no-cast round reset power but did not spend PP");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_first_power();
}
