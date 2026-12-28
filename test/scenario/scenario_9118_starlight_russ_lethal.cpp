// R12 / 2236 partial: 4648's once-per-battle lethal-damage survival, not crit or Starsea.
// DB effect_icon 1848, https://github.com/SeerAPI/seer-unity-assets
// Timing and HP sampling: https://www.bilibili.com/opus/945511435053563992
// Real factory + FSM: red hit and independent true hit; heal/clear guards; both time
// boundaries, boss, switch/reentry, and queued nonlethal damage followed by non-damage zero.
#include <array>
#include <memory>

#include <entities/pet_factory.h>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;
constexpr int kRuss = 4648;
constexpr int kMark = 2236;
constexpr int kMaxHp = 8000;
constexpr State kInput = State::OPERATION_CHOOSE_SKILL_MEDICAMENT;
constexpr State kFirst = State::BATTLE_ROUND_START;
constexpr State kLast = State::BATTLE_ROUND_REDUCTION_NEW_ROUND_END;

ElfPet load_pet(int id, std::array<int, 5> skills, int speed) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = skills;
    request.numerical_base = {1000, 1000, 500, 500, speed, kMaxHp};
    return PetFactory::create_pet(request);
}

void step_to(ScenarioBattle& battle, State state) {
    for (int i = 0; i < 64 && battle.state() != state && !battle.ctx().need_input() &&
                        battle.state() != State::FINISHED; ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), state, "real FSM reached the requested timing");
}

void pause_round(ScenarioBattle& battle, State state, bool foe_attacks = false) {
    CHECK_EQ(battle.state(), kInput, "begin from real action input");
    auto& ctx = battle.ctx();
    battle.submit_operation(0, Action::NONE, -1);
    ctx.debug_step_mode = true;
    battle.submit_operation(1, foe_attacks ? Action::SELECT_SKILL : Action::NONE,
                            foe_attacks ? 0 : -1);
    ctx.debug_step_mode = false;
    step_to(battle, state);
}

void switch_self(ScenarioBattle& battle, int slot) {
    CHECK_EQ(battle.state(), kInput, "switch from real action input");
    battle.submit_operation(0, Action::CHOOSE_PET, slot);
    battle.submit_operation(1, Action::NONE, -1);
    CHECK_EQ(battle.state(), kInput, "switch round completes");
    CHECK_EQ(battle.ctx().on_stage[0], slot, "switch changed the active slot");
}

EffectResult idle_probe(BattleContext*, const EffectArgs&) { return EffectResult::kOk; }

void arm_round_probe(BattleContext& ctx, int side) {
    constexpr State kProbeState = State::BATTLE_OLD_ROUND_END_2;
    constexpr int kProbeId = 9118;
    constexpr int kDuration = 9;
    Effect probe(kProbeId, 0, side, kDuration, EffectArgs{}, &idle_probe);
    auto node = std::make_unique<ContinuousEffect>(probe, kProbeState, side, kDuration,
                                                   ctx.roundCount);
    node->source_id_ = kProbeId;
    ctx.register_skill_effect(kProbeState, side, std::move(node));
    REQUIRE(ctx.has_round_effects(side));
}

void prepare_refill(BattleContext& ctx, int side) {
    pp_reduce(&ctx, side, 100);
    for (const auto& skill : ctx.getPet(side).skills) {
        REQUIRE(skill.pp == 0 && skill.maxPP > 0);
    }
}

void check_refill(BattleContext& ctx, int side, int expected_hp) {
    const auto& host = ctx.getPet(side);
    CHECK_EQ(host.hp(), expected_hp, "1 HP survival plus actual healing");
    CHECK_EQ(ctx.ws.last_heal_amount[side], expected_hp - 1, "survival point is not healing");
    for (const auto& skill : host.skills) {
        CHECK_EQ(skill.pp, skill.maxPP, "restore PP in every slot, including fifth skill");
    }
    CHECK_EQ(host.shield_bank_.quantity_of(kMark), expected_hp, "shield matches actual HP");
    CHECK_EQ(host.hood_bank_.quantity_of(kMark), expected_hp, "separate hood matches actual HP");
    CHECK(!ctx.pet_death_notified[side][ctx.on_stage[side]], "survival is before defeat");
}

void prepare_clears(BattleContext& ctx, int side) {
    const int foe = 1 - side;
    CHECK_EQ(stat_change(&ctx, foe, 0, 2), StatChangeResult::SUCCESS, "foe has a boost");
    CHECK_EQ(stat_change(&ctx, foe, 1, -1), StatChangeResult::SUCCESS, "foe also has a drop");
    CHECK_EQ(stat_change(&ctx, side, 1, 1), StatChangeResult::SUCCESS, "host has its own boost");
    arm_round_probe(ctx, foe);
    arm_round_probe(ctx, side);
}

void check_clears(const BattleContext& ctx, int side, bool stat_guarded, bool break_guarded) {
    const int foe = 1 - side;
    CHECK_EQ(ctx.ability_levels[foe][0], stat_guarded ? 2 : 0, "foe boost clear respects guard");
    CHECK_EQ(ctx.ability_levels[foe][1], -1, "foe drop is not a boost");
    CHECK_EQ(ctx.has_round_effects(foe), break_guarded, "foe round break respects guard");
    CHECK_EQ(ctx.ability_levels[side][1], 1, "host boost remains");
    CHECK(ctx.has_round_effects(side), "host round effect remains");
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto russ = load_pet(kRuss, {37383, 28737, 28738, 37387, 37381}, 200);
    auto filler = load_pet(6, {10004, 20010, 10018, 10024, 10046}, 400);
    filler.skills[0].must_hit = 1;
    filler.skills[0].critical_strike_rate = 0;
    const auto empty = PetFactory::create_empty_pet();
    CHECK_EQ(russ.soulMark.id, kMark, "factory selects real 2236");
    CHECK_EQ(russ.soulMark.monster_id, kRuss, "factory verifies exact DB host");
    const std::array front{russ, filler, empty, empty, empty, empty};
    const std::array bench{filler, russ, empty, empty, empty, empty};
    const std::array opponent{filler, empty, empty, empty, empty, empty};

    {
        ScenarioBattle battle(front, opponent);
        battle.start();
        pause_round(battle, State::BATTLE_FIRST_ATTACK_DAMAGE, /*foe_attacks=*/true);
        auto& ctx = battle.ctx();
        ctx.getPet(0).hp() = 1;  // Setup a lethal red hit, never fake the zero transition.
        prepare_refill(ctx, 0);
        prepare_clears(ctx, 0);
        battle.step();  // Barus's actual red hit.
        CHECK(ctx.resolvedDamage.final > 0, "the first hit really landed");
        check_refill(ctx, 0, kMaxHp);
        check_clears(ctx, 0, false, false);

        // Inject an independent follow-up at the real extra-action timing, not a Star
        // Emperor skill. True damage bypasses both protections but cannot spend the save again.
        step_to(battle, State::BATTLE_FIRST_EXTRA_ACTION);
        CHECK(ctx.getPet(0).hp() > 0, "the first hit's immediate save is visible at extra action");
        CHECK_EQ(deal_true_damage(&ctx, 0, kMaxHp, 1), FixedDamageResult::TARGET_DEFEATED,
                 "second damage application can still defeat Russ in the same round");
        CHECK_EQ(ctx.getPet(0).hp(), 0, "no second survival");
        battle.drive();
        CHECK_EQ(battle.state(), State::CHOOSE_AFTER_DEATH, "real death replacement follows");
    }
    {
        ScenarioBattle battle(front, opponent);
        auto& ctx = battle.ctx();
        ctx.is_boss_challenge = true;
        battle.start();
        pause_round(battle, kFirst);
        CHECK(ctx.is_boss_challenge, "this fixture is still a boss encounter at the lethal boundary");
        prepare_refill(ctx, 0);
        prepare_clears(ctx, 0);
        ctx.grant_immunity(0, ImmunityType::HEAL_BLOCK, coverage_all());
        ctx.grant_immunity(1, ImmunityType::STAT_CLEAR, coverage_all());
        CHECK_EQ(deal_true_damage(&ctx, 0, kMaxHp, 1), FixedDamageResult::SUCCESS,
                 "boss-valid at ROUND_START even with healing blocked");
        check_refill(ctx, 0, 1);
        check_clears(ctx, 0, true, false);
    }
    {
        ScenarioBattle battle(opponent, front);
        battle.start();
        pause_round(battle, kLast);
        auto& ctx = battle.ctx();
        prepare_refill(ctx, 1);
        prepare_clears(ctx, 1);
        ctx.heal_mod_pct[1] = -50;
        ctx.grant_immunity(0, ImmunityType::BREAK, coverage_all());
        CHECK_EQ(deal_true_damage(&ctx, 1, kMaxHp, 0), FixedDamageResult::SUCCESS,
                 "NEW_ROUND_END is inclusive for side 1 too");
        check_refill(ctx, 1, 1 + kMaxHp / 2);
        check_clears(ctx, 1, false, true);
    }
    {
        ScenarioBattle battle(bench, opponent);
        battle.start();
        switch_self(battle, 1);
        pause_round(battle, kFirst);
        auto& ctx = battle.ctx();
        CHECK_EQ(deal_true_damage(&ctx, 0, kMaxHp, 1), FixedDamageResult::SUCCESS,
                 "first regular switch-in arms the nonzero roster slot");
        CHECK_EQ(ctx.getPet(0).hp(), kMaxHp, "first survival on switch-in");
        battle.drive();
        switch_self(battle, 0);
        switch_self(battle, 1);
        pause_round(battle, kFirst);
        CHECK_EQ(deal_true_damage(&ctx, 0, kMaxHp, 1), FixedDamageResult::TARGET_DEFEATED,
                 "used charge persists across leaving and re-entering the stage");
    }
    for (State outside : {kInput, State::BATTLE_OLD_ROUND_END_2}) {
        ScenarioBattle battle(front, opponent);
        battle.start();
        if (outside != kInput) {
            pause_round(battle, outside);
        }
        auto& ctx = battle.ctx();
        CHECK_EQ(deal_true_damage(&ctx, 0, kMaxHp, 1), FixedDamageResult::TARGET_DEFEATED,
                 "real lethal damage outside the window does not fire 2236");
    }
    {
        ScenarioBattle battle(front, opponent);
        battle.start();
        pause_round(battle, kFirst);
        auto& ctx = battle.ctx();
        CHECK_EQ(deal_true_damage(&ctx, 0, 1, 1), FixedDamageResult::SUCCESS,
                 "queue a nonlethal TAKE_DAMAGE from the same source");
        CHECK_EQ(ctx.getPet(0).hp(), kMaxHp - 1, "nonlethal damage does not consume survival");
        CHECK_EQ(force_hp_to_zero(&ctx, 0, 1), HpZeroResult::EXECUTED, "force zero is not damage");
        battle.drive();  // Drain the earlier damage event while Russ is already at 0.
        CHECK_EQ(battle.state(), State::CHOOSE_AFTER_DEATH, "stale damage must not rescue forced zero");
        CHECK_EQ(ctx.getPet(0).hp(), 0, "no queued damage fallback");
    }
}
