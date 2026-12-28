// Effect 29: DB move 10994 (sole [29:30]); scenario_053 C5 establishes
// the fixed-pink primitive. A one-use native red immunity lets the real move
// leave an unambiguous FIXED landed-hit record at the decision to clone.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kMove = 10994;
constexpr int kBasic = 10001;
constexpr int kFixed = 30;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 1200);
    auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 90, 1200);
    foe.skills[0].must_hit = true;
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_fixed_record(const BattleContext& ctx) {
    const auto& landed = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
    CHECK(landed.valid && landed.actor == kCaster && landed.amount == kFixed &&
              landed.kind == static_cast<int>(DamageKind::FIXED),
          "the 29 fixed landed-hit record survives clone materialization");
}

int check_damage_events(const BattleContext& ctx, std::size_t begin, bool red_blocked) {
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_PINK_DAMAGE && e.actor == kCaster &&
               e.target == kFoe && e.amount == kFixed;
    }), 1, "one exact fixed pink segment landed on the target");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == static_cast<int>(DamageKind::FIXED) &&
               e.actor == kCaster && e.target == kFoe && e.amount == kFixed;
    }), 1, "generic landed-damage event also distinguishes FIXED from NORMAL");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_DAMAGE_IMMUNED && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
               e.actor == kCaster && e.target == kFoe && e.amount > 0;
    }), red_blocked ? 1 : 0, "the one-use immunity only suppressed the first red segment");
    int red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                e.actor == kCaster && e.target == kFoe) red += e.amount;
        }
    }
    CHECK(red_blocked ? red == 0 : red > 0, "pink damage must not be counted as red damage");
    return red;
}

void test_fixed() {
    Source mother(fixture(), 1234u);
    auto& ctx = mother.context();
    check_native(ctx.getPet(kCaster).skills[0], 29, {kFixed});
    const int hp = ctx.getPet(kFoe).hp();
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    CHECK(ctx.grant_immunity(kFoe, ImmunityType::DAMAGE, coverage_all(), 0, 0, 0, false,
                             EffectScope::ON_STAGE, 1) > 0,
          "fixture grants one native red-only immunity without a callback");
    const auto begin = ctx.tape_.samples().size();
    submit(mother, kCaster, Action::SelectSkill);
    submit(mother, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(check_damage_events(ctx, begin, true), 0, "no red segment landed in the first cast");
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 1, "the real move spent a use");
    CHECK_EQ(ctx.getPet(kFoe).hp(), hp - kFixed, "only the effect's fixed segment changed HP");
    check_fixed_record(ctx);

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    check_fixed_record(fork->context());
    CHECK_EQ(fork->context().getPet(kFoe).hp(), hp - kFixed, "the fixed HP loss survived cloning");
    parked.matches(fork->context(), "post-hit fixed-damage checkpoint");

    auto sibling = mother.clone();
    submit(*sibling, kCaster, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill);
    CHECK(sibling->context().getPet(kCaster).hp() < ctx.getPet(kCaster).hp(), "a divergent attack landed only in the sibling");
    parked.matches(ctx, "mother after divergent sibling attack");
    parked.matches(fork->context(), "other fork after divergent sibling attack");

    const auto both = [&](int side, Action action) {
        const Checkpoint before(ctx);
        submit(*fork, side, action);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, action);
        Checkpoint(ctx).matches(fork->context(), "matching fixed-damage replay");
    };
    const auto second = ctx.tape_.samples().size();
    both(kCaster, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(ctx);
    const int red = check_damage_events(ctx, second, false);
    CHECK_EQ(ctx.getPet(kFoe).hp(), hp - 2 * kFixed - red, "red and fixed damage sum only after each was independently verified");
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 2, "both actual casts spent PP");
    both(kCaster, Action::Skip);
    both(kFoe, Action::SelectSkill);
    fresh_decision(ctx);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_fixed();
}
