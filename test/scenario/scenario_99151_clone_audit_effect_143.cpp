// Effect 143: full DB move 14772 [143] reverses only the opponent's
// positive stages, by equal magnitude, without creating a lasting effect.
// Unmodified DB attribute moves put both teams in mixed-stage states first.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Levels = std::array<int, BattleContext::kAbilityLevelSlotCount>;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 14772, kBasic = 10037;
constexpr int kLeer = 20004, kResentment = 20053, kSwordsDance = 20010;
constexpr int kStrength = 20117, kAgility = 20017, kScaryFace = 20018;
constexpr Levels kNeutral{}, kOwn{2, 0, 0, 0, -2, 0}, kMixed{1, -1, 0, -2, 2, 0},
                 kReversed{-1, -1, 0, -2, -2, 0}, kSpeedNeutral{-1, -1, 0, -2, 0, 0},
                 kSpeedPositive{-1, -1, 0, -2, 2, 0};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kLeer, kResentment, kSwordsDance, kBasic}, 220, 100, 4200);
    const auto foe = scenario::make_pet(2, "audit fixture", {kStrength, kAgility, kScaryFace, kBasic, kBasic}, 100, 100, 4200);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kStrength, kAgility, kScaryFace, kBasic, kBasic}, 80, 100, 4200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool equal_levels(const BattleContext& ctx, int side, const Levels& expected) {
    return std::equal(expected.begin(), expected.end(), ctx.ability_levels[side]);
}

void check_levels(const BattleContext& ctx, const Levels& expected) {
    CHECK(equal_levels(ctx, kOwner, kOwn) && equal_levels(ctx, kFoe, expected),
          "the exact signed stages distinguish foe boosts, drops and zeroes from the untouched owner");
    for (int side : {kOwner, kFoe}) {
        for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
            CHECK_EQ(ctx.ws.view_levels[side][stat], ctx.ability_levels[side][stat], "the effective view agrees with each raw slot");
        }
    }
}

void check_no_window(const BattleContext& ctx) {
    CHECK(ctx.rule_center_.empty() && ctx.event_center_.watchers().empty() && ctx.plugin_storage.empty() &&
              ctx.abnormal_status_end_round == decltype(ctx.abnormal_status_end_round){},
          "143 does not grant a rule, watcher, anomaly or custom battle state");
    for (const auto* bucket : {&ctx.skills_effects, &ctx.soul_mark_effects, &ctx.suit_effects,
                               &ctx.passive_effects, &ctx.updater_effects}) {
        for (int side : {kOwner, kFoe}) {
            CHECK_EQ(bucket->active_round_count(side), 0, "143 leaves no live round effect");
            for (const auto& [timing, sides] : bucket->all()) {
                for (const auto& [key, node] : sides[side]) {
                    // The engine retains ordinary priority nodes and expired HIT dispatch entries.
                    const bool base_priority = timing == State::BATTLE_FIRST_MOVE_RIGHT &&
                                               node.getEffectId() == 0 && node.getDurationRounds() == -1;
                    CHECK(bucket == &ctx.skills_effects && (base_priority ||
                              (node.isActionOneShot() && node.isExpired(ctx.roundCount))),
                          "143 leaves only ordinary selection or expired action dispatch, not new timed state");
                }
            }
        }
    }
}

void attribute_round(auto& battle, int owner_slot, int foe_slot) {
    const auto& ctx = battle.context();
    const auto cast = [&](int side, int slot) {
        if (slot < 0) {
            submit(battle, side, Action::Skip);
            return;
        }
        CHECK(pet(ctx, side).skills[slot].type == SkillType::Attribute, "setup uses an original DB Attribute move");
        submit(battle, side, Action::SelectSkill, slot);
    };
    const int owner_pp = owner_slot < 0 ? 0 : pet(ctx, kOwner).skills[owner_slot].pp;
    const int foe_pp = pet(ctx, kFoe).skills[foe_slot].pp;
    cast(kOwner, owner_slot);
    cast(kFoe, foe_slot);
    fresh_decision(ctx);
    if (owner_slot >= 0) CHECK_EQ(pet(ctx, kOwner).skills[owner_slot].pp, owner_pp - 1, "the owner's genuine setup move paid PP");
    CHECK_EQ(pet(ctx, kFoe).skills[foe_slot].pp, foe_pp - 1, "the foe's genuine setup move paid PP");
}

void prepare(Source& battle) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& effect = check_native(move, 143, {});
    const auto& records = move.rawEffectRecords();
    CHECK(records.size() == 1 && records.front().effect_id == 143 && records.front().args.empty(),
          "14772's complete raw DB clause list is exactly [143] with no parameters");
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 130 && move.accuracy == 95 &&
              move.priority == 0 && move.maxPP == 10 && !move.must_hit && move.critical_strike_rate == 0.0f &&
              effect.args.owned_int_args == (std::vector<int>{kOwner, kFoe}),
          "the full 14772 carrier retains its original attack, hit rules and zero-parameter native effect");
    check_native(pet(ctx, kOwner).skills[1], 5, {1, 100, -1});
    check_native(pet(ctx, kOwner).skills[2], 5, {3, 100, -2});
    check_native(pet(ctx, kOwner).skills[3], 4, {0, 100, 2});
    check_native(pet(ctx, kFoe).skills[0], 4, {0, 100, 1});
    check_native(pet(ctx, kFoe).skills[1], 4, {4, 100, 2});
    check_native(pet(ctx, kFoe).skills[2], 5, {4, 100, -2});
    attribute_round(battle, 3, 0);
    attribute_round(battle, 1, 1);
    attribute_round(battle, 2, 2);
    check_levels(ctx, kMixed);
    check_no_window(ctx);
}

void reverse(auto& battle, const Levels& before, const Levels& after) {
    const auto& ctx = battle.context();
    check_levels(ctx, before);
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const int hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kOwner).skills[0].pp == pp - 1 && pet(ctx, kFoe).hp() < hp,
          "the unmodified 95-accuracy 14772 really hit this target and spent finite PP");
    check_levels(ctx, after);
    int expected_changes = 0;
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        if (before[stat] <= 0) continue;
        ++expected_changes;
        CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.actor == -1 && e.target == kFoe &&
                   e.stat_index == stat && e.level_delta == -2 * before[stat] && e.level_after == -before[stat];
        }), 1, "each genuine foe boost emits one equal-magnitude positive-to-negative change");
    }
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) { return e.type == EventType::EVENT_STAT_CHANGED; }),
             expected_changes, "existing drops, zeroes and owner stages emit no changes");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) { return e.type == EventType::EVENT_STAT_BOOSTS_LOST; }),
             0, "reversal is not the engine's clear or absorption event");
    check_no_window(ctx);
}

void test_reversal() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    reverse(mother, kMixed, kReversed);
    reverse(direct, kMixed, kReversed);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both real FSMs reached the same post-reversal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(equal_levels(replay, kFoe, kReversed) && equal_levels(replay, kOwner, kOwn),
          "143 clone materialized the exact original reversed and untouched ability_levels");
    parked.matches(replay, "the original hit, PP, stages and events survived materialization");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int old_hp = pet(other, kFoe).hp();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kFoe], 1, "the sibling really brought a reserve onto the field");
    reverse(*sibling, kNeutral, kNeutral);
    CHECK_EQ(other.seerRobot[kFoe].elfPets[0].hp(), old_hp, "the real alternate hit reached only the reserve");
    parked.matches(root, "switching and hitting another target did not advance the source");
    parked.matches(replay, "switching and hitting another target did not advance replay");
    const Checkpoint switched(other);

    const auto matched = [&](auto play) {
        const Checkpoint control(direct.context());
        play(*fork);
        control.matches(direct.context(), "replay did not advance the independent direct battle");
        parked.matches(root, "replay did not mutate the original reversed stages");
        switched.matches(other, "replay did not affect the switched sibling");
        play(direct);
        Checkpoint(direct.context()).matches(replay, "same-seed continuation agrees in HP, PP, stages, RNG and tape");
    };
    matched([](auto& battle) { reverse(battle, kReversed, kReversed); });
    matched([](auto& battle) {
        attribute_round(battle, -1, 1);
        check_levels(battle.context(), kSpeedNeutral);
    });
    matched([](auto& battle) {
        attribute_round(battle, -1, 1);
        check_levels(battle.context(), kSpeedPositive);
    });
    matched([](auto& battle) { reverse(battle, kSpeedPositive, kReversed); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_reversal();
}
