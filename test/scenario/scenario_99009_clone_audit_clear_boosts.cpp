// Effect 33: DB move 10998 and the positive-only clear rule in
// scenario_590 T2. Actual audited 4 and 5 casts set up mixed levels;
// clone both before and after the native dispel has changed them.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kDispel = 10998;
constexpr int kGrowl = 20002;
constexpr int kAgility = 20017;
constexpr int kBasic = 10001;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit fixture", {kDispel, kGrowl, kBasic, kBasic, kBasic}, 200, 60, 1200);
    const auto foe = scenario::make_pet(2, "audit fixture", {kAgility, kBasic, kBasic, kBasic, kBasic}, 100, 60, 1200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_levels(const BattleContext& ctx, int speed) {
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], speed, "the foe has exactly the expected persisted speed stage");
    CHECK_EQ(ctx.ws.view_levels[kFoe][kSpeed], speed, "the speed view agrees with the real stage");
    CHECK_EQ(ctx.ability_levels[kFoe][kAttack], -1, "the existing Attack drop survives the dispel");
    CHECK_EQ(ctx.ws.view_levels[kFoe][kAttack], -1, "the Attack view retains the drop too");
    CHECK(ctx.ability_levels[kCaster][kAttack] == 0 && ctx.ability_levels[kCaster][kSpeed] == 0,
          "the caster's levels are untouched");
}

int clears(const BattleContext& ctx, std::size_t begin) {
    return count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe &&
               e.amount == 1 && e.stat_loss_kind == 0;
    });
}

void both(Source& mother, BattleCloneBranch& fork, int side, Action action, int slot = 0) {
    const Checkpoint before(mother.context());
    submit(fork, side, action, slot);
    before.matches(mother.context(), "mother before matching the fork's input");
    submit(mother, side, action, slot);
    Checkpoint(mother.context()).matches(fork.context(), "matching replay at a dispel decision");
}

void test_clear() {
    Source mother(fixture(), 1234u);
    auto& ctx = mother.context();
    check_native(ctx.getPet(kCaster).skills[0], 33, {});
    check_native(ctx.getPet(kCaster).skills[1], 5, {kAttack, 100, -1});
    check_native(ctx.getPet(kFoe).skills[0], 4, {kSpeed, 100, 2});
    submit(mother, kCaster, Action::SelectSkill, 1);
    submit(mother, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    check_levels(ctx, 2);

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    check_levels(fork->context(), 2);
    parked.matches(fork->context(), "post-buff checkpoint before the dispel");
    const auto begin = ctx.tape_.samples().size();
    both(mother, *fork, kCaster, Action::SelectSkill);
    both(mother, *fork, kFoe, Action::Skip);
    fresh_decision(ctx);
    check_levels(ctx, 0);
    CHECK_EQ(clears(ctx, begin), 1, "only one positive stage was counted as cleared");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe &&
               e.stat_index == kSpeed && e.level_after == 0 && e.level_delta == -2;
    }), 1, "the positive stage actually went from +2 to 0");

    const Checkpoint cleared(ctx);
    auto continuation = mother.clone();
    check_levels(continuation->context(), 0);
    cleared.matches(continuation->context(), "clone after the dispel took effect");

    submit(*fork, kCaster, Action::Skip);
    submit(*fork, kFoe, Action::SelectSkill);
    check_levels(fork->context(), 2);
    cleared.matches(ctx, "the divergent fork's new boost did not reach the mother");
    cleared.matches(continuation->context(), "the second fork still has no positive stage");

    const auto empty_begin = ctx.tape_.samples().size();
    both(mother, *continuation, kCaster, Action::SelectSkill);
    both(mother, *continuation, kFoe, Action::Skip);
    fresh_decision(ctx);
    check_levels(ctx, 0);
    CHECK_EQ(count_events(ctx, empty_begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST;
    }), 0, "a real cast with nothing positive to remove is not a successful clear");
    both(mother, *continuation, kCaster, Action::Skip);
    both(mother, *continuation, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    check_levels(ctx, 2);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clear();
}
