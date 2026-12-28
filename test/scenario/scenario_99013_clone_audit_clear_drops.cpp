// Effect 3: DB move 10999 (sole [3], no parameters). The negative-only
// clear in clear_stat_drops leaves the user's boosts and the foe's drops
// alone. Real 4 and 5 casts establish all three before the clear.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kClear = 10999;
constexpr int kAgility = 20017;
constexpr int kGrowl = 20002;
constexpr int kBasic = 10001;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit fixture", {kClear, kAgility, kGrowl, kBasic, kBasic}, 200, 100, 1200);
    const auto foe = scenario::make_pet(2, "audit fixture", {kGrowl, kBasic, kBasic, kBasic, kBasic}, 100, 100, 1200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_levels(const BattleContext& ctx, int caster_attack) {
    CHECK_EQ(ctx.ability_levels[kCaster][kSpeed], 2, "the caster's retained Speed boost survived the clear and clone");
    CHECK_EQ(ctx.ability_levels[kCaster][kAttack], caster_attack, "only the caster's negative Attack is cleared");
    CHECK_EQ(ctx.ability_levels[kFoe][kAttack], -1, "the foe's negative Attack is not cleared");
    for (int side = 0; side < 2; ++side) {
        for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
            CHECK_EQ(ctx.ws.view_levels[side][stat], ctx.ability_levels[side][stat], "the level view agrees with its slot");
        }
    }
}

template <typename Battle>
void play(Battle& battle, int caster, int foe) {
    submit(battle, kCaster, caster < 0 ? Action::Skip : Action::SelectSkill, caster < 0 ? 0 : caster);
    submit(battle, kFoe, foe < 0 ? Action::Skip : Action::SelectSkill, foe < 0 ? 0 : foe);
    fresh_decision(battle.context());
}

void prepare(Source& battle) {
    auto& ctx = battle.context();
    check_native(ctx.getPet(kCaster).skills[0], 3, {});
    check_native(ctx.getPet(kCaster).skills[1], 4, {kSpeed, 100, 2});
    check_native(ctx.getPet(kCaster).skills[2], 5, {kAttack, 100, -1});
    check_native(ctx.getPet(kFoe).skills[0], 5, {kAttack, 100, -1});
    play(battle, 1, 0);
    play(battle, 2, -1);
    check_levels(ctx, -1);
}

void check_clear(const BattleContext& ctx, std::size_t begin, int count) {
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_STAT_CHANGED && event.target == kCaster &&
               event.stat_index == kAttack && event.level_delta == 1 && event.level_after == 0;
    }), count, "only a real removal emits the caster's Attack increase to zero");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_STAT_CHANGED;
    }), count, "no other stage changed during the clear cast");
}

void test_clear() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    auto& ctx = mother.context();
    const Checkpoint weakened(ctx);
    weakened.matches(direct.context(), "same-seed setup before the clear");
    auto before_clear = mother.clone();
    weakened.matches(before_clear->context(), "pre-clear clone retained both drops and the boost");
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    const int foe_hp = ctx.getPet(kFoe).hp();
    const auto begin = ctx.tape_.samples().size();
    play(*before_clear, 0, -1);
    weakened.matches(ctx, "clearing weakness in the fork left the source weakened");
    play(mother, 0, -1);
    play(direct, 0, -1);
    check_levels(ctx, 0);
    check_clear(ctx, begin, 1);
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 1, "the DB clear move was used");
    CHECK(ctx.getPet(kFoe).hp() < foe_hp, "the actual attack also landed red damage");

    const Checkpoint cleared(ctx);
    cleared.matches(before_clear->context(), "pre-clear fork executed the same attack and clear");
    cleared.matches(direct.context(), "direct play reached the same post-clear decision");
    auto fork = mother.clone();
    check_levels(fork->context(), 0);
    cleared.matches(fork->context(), "post-clear clone");

    play(*before_clear, -1, 0);
    check_levels(before_clear->context(), -1);
    cleared.matches(ctx, "new weakness in a sibling cannot reach the mother");
    cleared.matches(fork->context(), "new weakness in a sibling cannot reach the post-clear clone");
    const Checkpoint sibling(before_clear->context());

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint expected(direct.context());
        submit(*fork, side, action, slot);
        expected.matches(direct.context(), "advancing the fork cannot advance the direct battle");
        cleared.matches(ctx, "advancing the fork cannot advance the parked mother");
        sibling.matches(before_clear->context(), "advancing the fork cannot advance its sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(fork->context(), "same-seed replay after the clear");
        CHECK(fork->context().abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "every anomaly timer slot matched the direct battle");
    };
    both(kCaster, Action::Skip);
    both(kFoe, Action::SelectSkill);
    fresh_decision(fork->context());
    check_levels(fork->context(), -1);
    const auto repeat = direct.context().tape_.samples().size();
    both(kCaster, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(fork->context());
    check_levels(fork->context(), 0);
    check_clear(fork->context(), repeat, 1);
    const auto noop = direct.context().tape_.samples().size();
    both(kCaster, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(fork->context());
    check_levels(fork->context(), 0);
    check_clear(fork->context(), noop, 0);
    CHECK_EQ(fork->context().getPet(kCaster).skills[0].pp, pp - 3, "both replayed clear moves spent PP");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clear();
}
