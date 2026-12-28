// Core-only regression: scoped signed healing modifiers are not hard HEAL_BLOCK.
#include <entities/elf-pet.h>
#include <fsm/battleContext.h>
#include <plugin/core_api.h>
#include <primitives/battle_primitives.h>

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

ElfPet pet(int id) {
    const Skills blank(Skills::EmptyPetTag{});
    numerical_properties stats{};
    stats[NumericalPropertyIndex::HP] = 1000;
    return ElfPet(id, "healing fixture", {0, 0}, Gender::NONE, {}, {}, stats,
                  1000, 0, false, {blank, blank, blank, blank, blank});
}

void run() {
    const SeerRobot teams[] = {
        SeerRobot({pet(1), pet(2), pet(3), pet(4), pet(5), pet(6)}),
        SeerRobot({pet(7), pet(8), pet(9), pet(10), pet(11), pet(12)}),
    };
    BattleContext ctx(nullptr, teams, false, 1);
    ctx.on_stage[0] = 0;
    ctx.on_stage[1] = 0;
    ctx.currentState = State::BATTLE_ROUND_START;
    ctx.roundCount = 4;
    auto& rules = ctx.rule_center_;
    auto heal = [&](int side, int actual) {
        ctx.getPet(side).hp() = 400;
        heal_amount(&ctx, side, 200);
        check(ctx.getPet(side).hp() == 400 + actual && ctx.ws.last_heal_amount[side] == actual,
              "heal_implementation result or last_heal_amount differs");
    };

    const int reduction = rules.grant_heal_mod_pct(0, 0, 1, -100, 3, 4);
    check(reduction > 0 && !rules.has_round_type(0), "a modifier is not a breakable round effect");
    check(rules.heal_modifier_pct(0, 0, 3) == 0, "window cannot apply ahead of its start");
    heal(0, 0);
    heal(1, 200);
    ctx.heal_mod_pct[0] = 30;
    heal(0, 60);
    const int block = ctx.grant_immunity(0, ImmunityType::HEAL_BLOCK, coverage_all());
    check(block > 0, "hard block registered");
    heal(0, 0);
    rules.revoke(block);
    heal(0, 60);

    const int penalty = rules.grant_heal_mod_pct(0, 0, 2, -10, 8, 4);
    check(penalty != reduction, "different sources have independent handles");
    ctx.roundCount = 5;
    check(rules.grant_heal_mod_pct(0, 0, 1, -100, 3, 5) == reduction, "refresh reuses its handle");
    rules.tick_rounds();
    rules.clear_round_type(0);
    heal(0, 40);
    ctx.roundCount = 7;
    rules.cleanup(ctx.roundCount);
    heal(0, 40);
    ctx.roundCount = 8;
    rules.cleanup(ctx.roundCount);
    heal(0, 240);

    rules.grant_heal_mod_pct(0, 0, 1, -100, 3, 8);
    check(rules.heal_modifier_pct(0, 1, 8) == 0, "a different slot does not inherit the modifier");
    rules.clear_on_stage(0, 0);
    heal(0, 260);

    const int large = std::numeric_limits<int>::max();
    rules.grant_heal_mod_pct(0, 0, 3, large, 3, 8);
    rules.grant_heal_mod_pct(0, 0, 4, large, 3, 8);
    try {
        heal_amount(&ctx, 0, large);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("overflowing aggregate healing should be rejected before multiplication");
}

void lock_one_then_heal(BattleContext* ctx, const LethalDamageNotice& hit) {
    ctx->getPet(hit.side).hp() = 1;
    heal_amount(ctx, hit.side, 1000);
}

void run_block_all() {
    const SeerRobot teams[] = {
        SeerRobot({pet(1), pet(2), pet(3), pet(4), pet(5), pet(6)}),
        SeerRobot({pet(7), pet(8), pet(9), pet(10), pet(11), pet(12)}),
    };
    BattleContext ctx(nullptr, teams, false, 1);
    ctx.on_stage[0] = ctx.on_stage[1] = 0;
    ctx.currentState = State::BATTLE_ROUND_START;
    ctx.roundCount = 2;
    auto& rule = ctx.rule_center_;
    auto& bearer = ctx.getPet(0);
    bearer.hp() = 400;
    auto& opponent = ctx.getPet(1);
    opponent.hp() = 1000;

    const int handle = rule.grant_heal_block_all(0, 0, 1, 3, ctx.roundCount);
    check(handle > 0 && rule.grant_heal_block_all(0, 0, 1, 3, ctx.roundCount) == handle,
          "same bearer and source refresh the same strong block");
    check(!rule.has_round_type(0), "strong block does not present as a breakable window");
    rule.clear_round_type(0);
    rule.tick_rounds();
    const int boost = rule.grant_heal_mod_pct(0, 0, 1, 150, 4, ctx.roundCount);
    check(boost != handle && rule.heal_modifier_pct(0, 0, ctx.roundCount) == 150,
          "healing modifier and full block can coexist with the same source");
    bool saw_recovery = false;
    ctx.event_center_.register_watcher(EventType::EVENT_HEAL_RESTORED, 0, ctx.roundCount, 0, false,
        [&](BattleContext*, const BattleEvent&) { saw_recovery = true; }, WatcherScope::TEAM);
    heal_amount(&ctx, 0, 200);
    check(bearer.hp() == 400 && ctx.ws.last_heal_amount[0] == 0, "positive modifiers cannot overcome full block");
    ctx.event_center_.drain(&ctx, ctx.roundCount);
    check(!saw_recovery, "blocked recovery does not emit a recovery event");
    drain_hp(&ctx, 0, 1, 5);
    check(bearer.hp() == 400 && opponent.hp() == 800, "the drain still subtracts HP, only recovery is blocked");
    reset_hp(&ctx, 0, 50);
    check(bearer.hp() == 500, "HP reset still sets the requested ratio");

    ctx.register_lethal_damage_hook(0, 0, 2, &lock_one_then_heal);
    deal_damage(&ctx, 0, 500, DamageKind::TRUE_DMG, 1);
    check(bearer.hp() == 1 && ctx.ws.last_heal_amount[0] == 0, "a lethal survival floor is not healing");
    bearer.hp() = 0;
    check(defeat_pet(&ctx, 0, 0, 1, DefeatCause::EFFECT) == DefeatResult::DEFEATED, "fixture registers defeat");
    check(revive_pet(&ctx, 0, 0, 500) < 0 && bearer.hp() == 0 && ctx.is_death_registered(0, 0),
          "blocked revival must not reset the defeat record");
    ctx.seerRobot[0].elfPets[1].hp() = 0;
    check(revive_pet(&ctx, 0, 1, 500) == 500, "a different slot may still revive");

    rule.revoke(handle);
    const int ordinary = ctx.grant_immunity(0, ImmunityType::HEAL_BLOCK, coverage_all());
    check(ordinary > 0 && revive_pet(&ctx, 0, 0, 500) == 500 && !ctx.is_death_registered(0, 0),
          "ordinary heal block does not reject revival");
    rule.revoke(ordinary);
    heal_amount(&ctx, 0, 40);
    check(bearer.hp() == 600, "revoking the hard block did not revoke the independent positive modifier");
}

void run_hp_ratio_swap() {
    const SeerRobot teams[] = {
        SeerRobot({pet(1), pet(2), pet(3), pet(4), pet(5), pet(6)}),
        SeerRobot({pet(7), pet(8), pet(9), pet(10), pet(11), pet(12)}),
    };
    BattleContext ctx(nullptr, teams, false, 1);
    constexpr int kLeftSlot = 2;
    constexpr int kRightSlot = 4;
    ctx.on_stage[0] = kLeftSlot;
    ctx.on_stage[1] = kRightSlot;
    ctx.currentState = State::BATTLE_FIRST_SKILL_EFFECT;
    auto& left = ctx.getPet(0);
    auto& right = ctx.getPet(1);
    auto& left_max = left.numericalBase[NumericalPropertyIndex::HP];
    auto& right_max = right.numericalBase[NumericalPropertyIndex::HP];
    auto swap = [&] { core_api().swap_hp_ratios(&ctx); };
    auto check_hp = [&](int a, int b, const char* message) { check(left.hp() == a && right.hp() == b, message); };

    left.hp() = 137;
    left_max = 503;
    right.hp() = 280;
    right_max = 701;
    ctx.rule_center_.grant_heal_block_all(0, kLeftSlot, 1, 3, ctx.roundCount);
    ctx.grant_immunity(0, ImmunityType::HEAL_BLOCK, coverage_all());
    ctx.heal_mod_pct[0] = -100;
    right.shield_bank_.add(0, 80, 1, 0);
    right.hood_bank_.add(0, 70, 1, 0);
    ctx.ws.last_heal_amount[0] = 17;
    ctx.last_damage_actor[1][kRightSlot] = 0;
    const int red = static_cast<int>(DamageKind::NORMAL);
    ctx.last_landed_hit[1][kRightSlot] = {0, 38, red, true};
    swap();
    check_hp(200, 190, "swap reads both old exact ratios and floors the final points only");
    check(ctx.seerRobot[0].elfPets[0].hp() == 1000 && ctx.seerRobot[1].elfPets[0].hp() == 1000,
          "swap affects only the actual on-stage slots");
    check(right.shield_bank_.total() == 80 && right.hood_bank_.total() == 70,
          "neither red shields nor pink hoods intercept a reset");
    const auto& last = ctx.last_landed_hit[1][kRightSlot];
    check(ctx.event_center_.quiescent() && ctx.ws.last_heal_amount[0] == 17 && last.valid &&
              last.kind == red && last.amount == 38 && last.actor == 0 && ctx.last_damage_actor[1][kRightSlot] == 0,
          "reset publishes no heal, hit or exhaustion event and preserves old bookkeeping");

    left.hp() = 1'000'000'000;
    left_max = 2'000'000'000;
    right.hp() = 750'000'000;
    right_max = 1'000'000'000;
    swap();
    check_hp(1'500'000'000, 500'000'000, "the cross multiplication uses 64-bit intermediates");

    left.hp() = 1;
    left_max = 1000;
    right.hp() = 1;
    right_max = 2;
    swap();
    check_hp(500, 1, "a positive ratio below one point does not manufacture a defeat");
    check(ctx.event_center_.quiescent() && !ctx.is_death_registered(1, kRightSlot),
          "positive-to-positive exchange stays out of the death path");

    left.hp() = 1010;
    right.hp() = 1;
    swap();
    check_hp(500, 2, "a ratio above full health is clamped rather than creating overcap HP");

    ctx.on_stage[1] = -1;
    swap();
    check_hp(500, 2, "invalid on-stage slot aborts both assignments");
    ctx.on_stage[1] = kRightSlot;
    right_max = 0;
    swap();
    check_hp(500, 2, "invalid denominator aborts both assignments");
    right_max = 2;
    right.hp() = 0;
    swap();
    check_hp(500, 0, "zero HP even before formal defeat cannot be revived by swapping");
    check(defeat_pet(&ctx, 1, kRightSlot, 0, DefeatCause::EFFECT) == DefeatResult::DEFEATED,
          "fixture registers formal defeat");
    right.hp() = 1;  // An inconsistent slot still has a defeat record: never bypass revive_pet.
    swap();
    check_hp(500, 1, "a formally defeated slot is ineligible even if HP is stale");
}

}  // namespace

int main() {
    try {
        run();
        run_block_all();
        run_hp_ratio_swap();
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
