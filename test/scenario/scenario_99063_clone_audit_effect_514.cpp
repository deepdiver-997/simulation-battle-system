// Effect 514: 14711 [514:20] deals a percentage of the target's current
// missing HP. A native one-use red ward preserves its separate landed record.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 14711;
constexpr int kBasic = 10037;
constexpr int kMax = 2000;
constexpr int kLost = 560;
constexpr int kPercent = 20;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    foe.hp() -= kLost;
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

int hp(const BattleContext& ctx, int slot) { return ctx.seerRobot[kFoe].elfPets[slot].hp(); }

void check_damage(const BattleContext& ctx, std::size_t from, int slot, int before, bool red_ward) {
    const int expected = (kMax - before) * kPercent / 100;
    int red = 0, pink = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
            else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE) && e.amount == expected && red == 0,
                      "the exactly sized percent-value segment precedes red damage");
                ++pink;
            }
        }
    }
    CHECK_EQ(ctx.on_stage[kFoe], slot, "damage was settled on the actual target slot");
    CHECK_EQ(pink, expected > 0 ? 1 : 0, "a full target has zero missing-HP segment");
    CHECK(red_ward ? red == 0 : red > 0, "only the first attack had a red-only ward");
    CHECK_EQ(hp(ctx, slot), before - red - expected, "both damage amounts reconcile to authoritative HP");
}

void check_record(const BattleContext& ctx) {
    const auto& last = ctx.last_landed_hit[kFoe][0];
    CHECK(last.valid && last.actor == kOwner && last.kind == static_cast<int>(DamageKind::PERCENT_VALUE) &&
              last.amount == kLost * kPercent / 100,
          "514 clone materialized the original percent-value last landed hit");
}

void first(Source& source) {
    auto& ctx = source.context();
    const auto& skill = ctx.getPet(kOwner).skills[0];
    check_native(skill, 514, {kPercent});
    CHECK(skill.id == kMove && skill.accuracy == 100 && !skill.must_hit && skill.priority == 1,
          "the source uses the real DB attack and base priority unchanged");
    const int pp = skill.pp;
    CHECK(ctx.grant_immunity(kFoe, ImmunityType::DAMAGE, coverage_all(), 0, 0, 0, false,
                             EffectScope::ON_STAGE, 1) > 0, "one real red-only ward isolates the initial percent hit");
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(skill.pp, pp - 1, "using the DB carrier spent PP");
    check_damage(ctx, from, 0, kMax - kLost, true);
    check_record(ctx);
}

void test_missing_hp() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    first(mother);
    first(direct);
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "same-seed direct battle reached the same percent damage record");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_record(replay);
    parked.matches(replay, "the clone preserved the post-hit decision");

    auto sibling = mother.clone();
    const auto sibling_from = sibling->context().tape_.samples().size();
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(sibling->context());
    check_damage(sibling->context(), sibling_from, 1, kMax, false);
    CHECK_EQ(hp(sibling->context(), 0), hp(ctx, 0), "the old injured pet was untouched on the bench");
    parked.matches(ctx, "a different target in the sibling did not change the mother");
    parked.matches(replay, "a different target in the sibling did not change the other fork");
    const Checkpoint switched(sibling->context());
    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(ctx, "the source retained original HP and landed record");
        switched.matches(sibling->context(), "the switched sibling stayed independent");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "same-seed damage, levels, PP, and buckets agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly timers agree");
    };
    for (int i = 0; i < 2; ++i) {
        const int before = hp(replay, 0);
        const auto from = replay.tape_.samples().size();
        both(kOwner, Action::SelectSkill);
        both(kFoe, Action::Skip);
        fresh_decision(replay);
        check_damage(replay, from, 0, before, false);
    }
    check_record(ctx);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_missing_hp();
}
