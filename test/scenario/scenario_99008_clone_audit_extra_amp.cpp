// Effect 693: SQLite move 24567 [693:2,100]; scenario_049 pins the damage
// detector ahead of the extra multiplier. The DB has no NextRounds override
// for 693; keep the existing earlier/later cast window convention.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 693;
constexpr int kWard = 24567;
constexpr int kAttack = 10001;
constexpr int kRounds = 2;
constexpr int kExtra = 100;
constexpr int kGeneric = 50;
constexpr int kFlat = 7;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture(bool early) {
    const auto pet = [](int id, int move, int speed) {
        auto p = scenario::make_pet(id, "audit fixture", {move, kAttack, kAttack, kAttack, kAttack}, speed, 100, 1800);
        for (auto& skill : p.skills) skill.must_hit = true;
        return p;
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({pet(1, kWard, early ? 300 : 100), pet(2, kAttack, 150), empty, empty, empty, empty}),
            SeerRobot({pet(3, kAttack, 200), empty, empty, empty, empty, empty})};
}

void arm_generic_amp(BattleContext& ctx) {
    // Only seed inputs to AMP. Both native pipeline phases still do their own
    // arithmetic. The flat term also makes the operations noncommutative for even bases.
    ctx.register_default_damage_effect(DamagePhase::GUARD_DETECT, kOwner, DamageEffectCategory::DETECT,
        [](BattleContext* battle, int owner) {
            if (battle->resolvedDamage.attackerId != owner) return;
            battle->ws.damage_add_pct[owner] = kGeneric;
            battle->ws.damage_add_flat[owner] = kFlat;
        }, BattleCallbackCopy::Audited);
}

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    const ContinuousEffect* live = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        (void)key;
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) ||
            node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!live, "there is only one live 693 tick for the source");
        live = &node;
    }
    return live;
}

void check_tick(const BattleContext& ctx, int start, EffectFn cast) {
    const auto* node = live_tick(ctx);
    CHECK(node, "the live 693 ROUND_START node survives clone materialization");
    CHECK(node->owner() == kOwner && node->getTriggerState() == kTiming && node->source_id_ == kEffect &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->getRegisteredRound() == start &&
              node->getDurationRounds() == kRounds && node->isRoundEffect() && !node->isActionOneShot(),
          "the node keeps its original start, duration, owner and lifecycle");
    const auto& effect = *node->getEffect();
    CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe, kExtra} &&
           effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{3}),
          "the tick shares the registered identity and retains its owned operands");
}

void check_damage(const BattleContext& ctx, int hp_before, bool boosted) {
    const auto& damage = ctx.resolvedDamage;
    const int base = ctx.ws.guard_detect_damage[kFoe];
    CHECK(ctx.ws.guard_detect_happened[kFoe] && base > 0 && damage.isRed &&
              damage.attackerId == kOwner && damage.defenderId == kFoe,
          "the natural red damage was sampled before either amp phase");
    const int generic = base * 150 / 100 + kFlat;
    CHECK_EQ(damage.addPct, kGeneric, "only the generic percentage belongs to AMP");
    CHECK_EQ(ctx.ws.damage_add_extra_mul[kOwner][0], boosted ? kExtra : 0, "the extra input follows the window");
    CHECK_EQ(damage.final, boosted ? 2 * generic : generic, "AMP_EXTRA multiplies the rounded and flat-adjusted AMP result");
    const auto& target = ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]];
    CHECK_EQ(hp_before - target.hp(), damage.final, "the red pipeline result actually landed");
}

void test_amp(bool early) {
    Source mother(fixture(early), 1234u);
    auto& ctx = mother.context();
    arm_generic_amp(ctx);
    const auto cast = check_native(ctx.getPet(kOwner).skills[0], kEffect, {kRounds, kExtra}).logic;
    const int cast_round = ctx.roundCount;
    const int start = cast_round + (early ? 0 : 1);
    submit(mother, kOwner, Action::SelectSkill);
    submit(mother, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == (early ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
          "fixture exercised the intended cast order");
    CHECK_EQ(ctx.ws.damage_add_extra_mul[kOwner][0], 0, "the cast does not write an immediate multiplier");
    check_tick(ctx, start, cast);

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    check_tick(fork->context(), start, cast);
    parked.matches(fork->context(), "post-cast 693 checkpoint");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    CHECK(sibling->context().on_stage[kOwner] == 1 && !live_tick(sibling->context()),
          "switching invalidates only that branch's on-stage multiplier");
    parked.matches(ctx, "mother after sibling switch");
    parked.matches(fork->context(), "other fork after sibling switch");

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(ctx);
        submit(*fork, side, action, slot);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, action, slot);
        Checkpoint(ctx).matches(fork->context(), "matching red damage replay through expiry");
    };
    for (int n = 1; n <= kRounds + 1; ++n) {
        CHECK_EQ(ctx.roundCount, cast_round + n, "one round per pair of inputs");
        const bool boosted = ctx.roundCount < start + kRounds;
        if (boosted) check_tick(ctx, start, cast);
        else CHECK(!live_tick(ctx), "the multiplier is inactive at the expiry boundary");
        const int hp_before = ctx.getPet(kFoe).hp();
        both(kOwner, Action::SelectSkill, 1);
        both(kFoe, Action::Skip);
        fresh_decision(ctx);
        check_damage(ctx, hp_before, boosted);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_amp(true);
    test_amp(false);
}
