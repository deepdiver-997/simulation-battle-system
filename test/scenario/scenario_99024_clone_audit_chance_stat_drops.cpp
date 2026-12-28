// Effect 749: SQLite move 24314, complete native chain [749] / [50,1].
// stat_dispel.cpp rolls once for all six stages; stat_drop clamps each at -6.
// Starting from zero, a natural 49 triggers and creates the clone decision. A
// ticket of 50 then fails without a skill miss; further native casts reach -6
// and prove that a successful roll at the floor creates no stage-change event.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kMove = 24314;
constexpr int kPlainAttack = 10037;
constexpr int kChance = 50;
constexpr int kDrop = 1;
constexpr int kFloor = -6;
constexpr int kSlots = 6;
static_assert(BattleContext::kAbilityLevelSlotCount == kSlots);
constexpr unsigned int kSeed = 308149u;
constexpr std::array<int, 8> kTickets{49, 50, 44, 38, 33, 44, 44, 45};
constexpr std::array<int, kTickets.size()> kLevels{-1, -1, -2, -3, -4, -5, -6, -6};

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster",
        {kMove, kPlainAttack, kPlainAttack, kPlainAttack, kPlainAttack}, 200, 100, 1200);
    const auto foe = scenario::make_pet(2, "audit opponent",
        {kPlainAttack, kPlainAttack, kPlainAttack, kPlainAttack, kPlainAttack}, 100, 90, 1200);
    const auto reserve = scenario::make_pet(3, "audit reserve",
        {kPlainAttack, kPlainAttack, kPlainAttack, kPlainAttack, kPlainAttack}, 90, 80, 1200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    const auto& effect = check_native(skill, 749, {kChance, kDrop});
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 &&
              skill.accuracy == 100 && skill.must_hit && skill.maxPP == 10 &&
              skill.effectBranches().size() == 1 && skill.carryEffects.empty() && effect.left_round == 0,
          "retain the original sure-hit status move and its sole one-shot native clause");
}

void check_levels(const BattleContext& ctx, int foe_level) {
    for (int stat = 0; stat < kSlots; ++stat) {
        CHECK_EQ(ctx.ability_levels[kFoe][stat], foe_level, "opponent's authoritative stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kFoe][stat], foe_level, "opponent's mirrored stage in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kCaster][stat], 0, "caster's authoritative stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kCaster][stat], 0, "caster's mirrored stage in slot " << stat);
    }
}

void check_cast_events(const BattleContext& ctx, std::size_t begin, int before, int after) {
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kCaster && e.target == kFoe &&
               e.skill_id == kMove && e.used_attribute;
    }), 1, "the full DB status move was used even on the failed effect roll");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_HIT && e.actor == kCaster && e.target == kFoe;
    }), 1, "749 can fail its gate even though the skill itself hit");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_INVALID || e.type == EventType::EVENT_TAKE_DAMAGE;
    }), 0, "none of these casts was invalid or damaged either pet");

    std::array<int, kSlots> counts{};
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_STAT_CHANGED) continue;
            CHECK(e.target == kFoe && e.stat_index >= 0 && e.stat_index < kSlots &&
                      e.level_delta == -kDrop && e.level_after == after && after == before - kDrop,
                  "a 749 event represents one real opponent stage drop, never a no-op");
            ++counts[e.stat_index];
        }
    }
    for (int stat = 0; stat < kSlots; ++stat) {
        CHECK_EQ(counts[stat], before != after ? 1 : 0,
                 "one event per slot on a real drop; none on a failed gate or at the floor: " << stat);
    }
}

void check_cast(auto& battle, std::size_t index, auto&& advance) {
    auto& ctx = battle.context();
    const int before = index == 0 ? 0 : kLevels[index - 1];
    const int after = kLevels[index];
    check_levels(ctx, before);
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    const int caster_hp = ctx.getPet(kCaster).hp();
    const int foe_hp = ctx.getPet(kFoe).hp();
    auto expected_rng = ctx.rng();
    // Must-hit status move: no accuracy, crit or red variance draw. This copy
    // predicts the single natural effect ticket without changing the live stream.
    const int ticket = expected_rng.next() % 100;
    CHECK_EQ(ticket, kTickets[index], "the unforced battle stream reaches the recorded 749 ticket");
    CHECK_EQ(after, ticket < kChance ? std::max(kFloor, before - kDrop) : before,
             "the exact ticket distinguishes the failed roll from a success at the floor");

    advance(kCaster, Action::SelectSkill);
    advance(kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "one real round completed");
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 1, "each actual use spends PP even without a drop");
    CHECK_EQ(ctx.getPet(kCaster).hp(), caster_hp, "caster HP is unchanged");
    CHECK_EQ(ctx.getPet(kFoe).hp(), foe_hp, "opponent HP is unchanged");
    CHECK_EQ(ctx.rng().state(), expected_rng.state(), "the post-cast RNG cursor matches the single 749 roll");
    CHECK_EQ(ctx.rng().draw_count(), expected_rng.draw_count(), "749 draws once for all six stages, not once per slot");
    check_levels(ctx, after);
    check_cast_events(ctx, begin, before, after);
}

void first_cast(Source& battle) {
    check_carrier(battle.context().getPet(kCaster).skills[0]);
    check_cast(battle, 0, [&](int side, Action action) { submit(battle, side, action); });
}

void test_chance_stat_drops() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    first_cast(mother);
    first_cast(direct);
    auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent FSM at the real successful-749 decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kFoe][kAbilityLevelIndexHit], -kDrop,
             "749 clone materialized the nonzero authoritative Accuracy stage in ability_levels");
    check_levels(replay, -kDrop);
    parked.matches(replay, "clone after all six stages dropped");

    auto sibling = mother.clone();
    submit(*sibling, kCaster, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kFoe], 1, "only the divergent branch switched to the reserve");
    CHECK_EQ(switched.getPet(kCaster).skills[0].pp, ctx.getPet(kCaster).skills[0].pp,
             "the divergent branch did not spend another carrier use");
    check_levels(switched, 0);
    parked.matches(ctx, "opponent switch did not advance the mother");
    parked.matches(replay, "opponent switch did not advance the replay branch");
    check_levels(ctx, -kDrop);
    check_levels(replay, -kDrop);
    const Checkpoint sibling_parked(switched);

    for (std::size_t index = 1; index < kTickets.size(); ++index) {
        check_cast(*fork, index, [&](int side, Action action) {
            submit(*fork, side, action);
            submit(direct, side, action);
            Checkpoint(direct.context()).matches(replay, "749 replay vs independent FSM after each input");
            parked.matches(ctx, "replay never advanced the mother");
            sibling_parked.matches(switched, "replay never advanced the switched sibling");
        });
        fresh_decision(direct.context());
        check_levels(direct.context(), kLevels[index]);
        check_levels(ctx, -kDrop);
        check_levels(switched, 0);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_chance_stat_drops();
}
