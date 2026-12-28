// Effect 58: SQLite move 20500 (sole clause [58], args [2]); scenario_053 C10
// confirms the mandatory crit overrides a zero natural crit rate. The clone
// must retain the ROUND_START tick that writes this round's critical flag.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 58;
constexpr int kMove = 20500;
constexpr int kBasic = 10001;
constexpr int kRounds = 2;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture() {
    const auto pet = [](int id, int move, int speed) {
        return scenario::make_pet(id, "audit fixture", {move, kBasic, kBasic, kBasic, kBasic}, speed, 80, 1200);
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({pet(1, kMove, 200), pet(2, kBasic, 150), empty, empty, empty, empty}),
            SeerRobot({pet(3, kBasic, 100), empty, empty, empty, empty, empty})};
}

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    const ContinuousEffect* live = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        (void)key;
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) ||
            node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!live, "there is only one live 58 tick for the source");
        live = &node;
    }
    return live;
}

void check_tick(const BattleContext& ctx, int cast_round, EffectFn cast) {
    const auto* node = live_tick(ctx);
    CHECK(node, "the live 58 ROUND_START node survives clone materialization");
    CHECK(node->owner() == kOwner && node->getTriggerState() == kTiming && node->source_id_ == kEffect &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->getRegisteredRound() == cast_round + 1 &&
              node->getDurationRounds() == kRounds && node->isRoundEffect() && !node->isActionOneShot(),
          "the tick retains its original stage window and registration metadata");
    const auto& effect = *node->getEffect();
    CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe} &&
           effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{2}),
          "the tick uses the cast's audited function with distinct self-owned arguments");
}

void test_critical() {
    Source mother(fixture(), 1234u);
    auto& ctx = mother.context();
    const auto cast = check_native(ctx.getPet(kOwner).skills[0], kEffect, {kRounds}).logic;
    const Checkpoint before_cast(ctx);
    cast(&ctx, EffectArgs(std::vector{kOwner, kFoe}));
    before_cast.matches(ctx, "an untagged, truncated crit cast cannot execute a tick");
    CHECK_EQ(ctx.getPet(kOwner).skills[1].critical_strike_rate, 0, "Tackle has zero natural crit chance");
    const int cast_round = ctx.roundCount;
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    submit(mother, kOwner, Action::SelectSkill);
    submit(mother, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(!ctx.ws.must_crit[kOwner], "the cast does not preemptively set this round's flag");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the real 20500 cast spent PP");
    check_tick(ctx, cast_round, cast);

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    check_tick(fork->context(), cast_round, cast);
    parked.matches(fork->context(), "post-cast mandatory crit checkpoint");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    CHECK(sibling->context().on_stage[kOwner] == 1 && !live_tick(sibling->context()),
          "switching out invalidates only that branch's on-stage tick");
    parked.matches(ctx, "mother after sibling switch");
    parked.matches(fork->context(), "other fork after sibling switch");

    const auto both = [&](int side, Action action, int index = 0) {
        const Checkpoint before(ctx);
        submit(*fork, side, action, index);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, action, index);
        Checkpoint(ctx).matches(fork->context(), "matching crit replay through expiry");
    };
    for (int round = 1; round <= kRounds + 1; ++round) {
        const bool boosted = round <= kRounds;
        if (boosted) check_tick(ctx, cast_round, cast);
        else CHECK(!live_tick(ctx), "the crit tick is no longer active at expiry");
        const int hp = ctx.getPet(kFoe).hp();
        both(kOwner, Action::SelectSkill, 1);
        both(kFoe, Action::Skip);
        fresh_decision(ctx);
        CHECK(ctx.getPet(kFoe).hp() < hp && ctx.resolvedDamage.isCrit == boosted &&
                  ctx.crit_happened[kOwner] == boosted && ctx.ws.must_crit[kOwner] == boosted,
              "a real Tackle is critical in both window rounds and ordinary after expiry");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_critical();
}
