// Effect 843: SQLite move 28469 (sole clause [843], args [4,2]); scenario_871
// establishes that the priority bonus starts next round and expires on schedule.
// Clone the active window with the real MOVE_RIGHT node still in the skill bucket.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 843;
constexpr int kMove = 28469;
constexpr int kBasic = 10001;
constexpr int kRounds = 4;
constexpr int kBonus = 2;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot, 2> fixture() {
    const auto pet = [](int id, int move, int speed) {
        return scenario::make_pet(id, "audit fixture", {move, kBasic, kBasic, kBasic, kBasic}, speed, 50, 1200);
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({pet(1, kMove, 100), pet(2, kBasic, 150), empty, empty, empty, empty}),
            SeerRobot({pet(3, kBasic, 400), empty, empty, empty, empty, empty})};
}

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    const ContinuousEffect* live = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        (void)key;
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) ||
            node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!live, "there is only one live 843 tick for the source");
        live = &node;
    }
    return live;
}

void check_tick(const BattleContext& ctx, int cast_round, EffectFn cast) {
    const auto* node = live_tick(ctx);
    CHECK(node, "the live 843 MOVE_RIGHT node survives clone materialization");
    CHECK(node->owner() == kOwner && node->getTriggerState() == kTiming && node->source_id_ == kEffect &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->getRegisteredRound() == cast_round + 1 &&
              node->getDurationRounds() == kRounds && node->isRoundEffect() && !node->isActionOneShot(),
          "source, epoch and next-round window are preserved, not rebuilt");
    const auto& effect = *node->getEffect();
    CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe, kBonus} &&
           effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{3}),
          "the persistent tick uses the cast's audited identity and its own compact payload");
}

void test_priority() {
    Source mother(fixture(), 1234u);
    auto& ctx = mother.context();
    const auto cast = check_native(ctx.getPet(kOwner).skills[0], kEffect, {kRounds, kBonus}).logic;
    const Checkpoint before_cast(ctx);
    cast(&ctx, EffectArgs(std::vector{kOwner, kFoe, kBonus}));
    before_cast.matches(ctx, "an untagged, truncated cast must not execute the tick");
    const int cast_round = ctx.roundCount;
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    submit(mother, kOwner, Action::SelectSkill);
    submit(mother, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2 && ctx.ws.preemptive_level[kOwner] == 0,
          "casting the window cannot change the casting round's first mover");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the DB move actually spent a use");
    check_tick(ctx, cast_round, cast);

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    check_tick(fork->context(), cast_round, cast);
    parked.matches(fork->context(), "post-cast priority checkpoint");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    const auto& switched = sibling->context();
    CHECK(switched.on_stage[kOwner] == 1 && !live_tick(switched), "switching invalidates the on-stage window");
    parked.matches(ctx, "only the switching branch lost the priority window");
    parked.matches(fork->context(), "the other fork still has the window");

    const auto both = [&](int side, int skill) {
        const Checkpoint before(ctx);
        submit(*fork, side, Action::SelectSkill, skill);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, Action::SelectSkill, skill);
        Checkpoint(ctx).matches(fork->context(), "matching priority replay through expiry");
    };
    for (int round = 1; round <= kRounds + 1; ++round) {
        const bool boosted = round <= kRounds;
        CHECK_EQ(ctx.roundCount, cast_round + round, "one fresh decision per round");
        if (boosted) check_tick(ctx, cast_round, cast);
        else CHECK(!live_tick(ctx), "there is no active tick at the expiry boundary");
        both(kOwner, 1);
        both(kFoe, 0);
        fresh_decision(ctx);
        CHECK_EQ(ctx.ws.preemptive_level[kOwner], boosted ? kBonus : 0, "exact bonus during each round of the window");
        CHECK(ctx.ws.preemptive_right == (boosted ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
              "the slower caster moves first only within the window");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_priority();
}
