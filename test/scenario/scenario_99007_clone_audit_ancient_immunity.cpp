// Effect 48: SQLite move 22179 (sole clause [48], args [3]); scenario_057
// distinguishes Ancient immunity from Modern reflection. Clone a real Ancient
// ticket and exercise both anomaly channels without adding unaudited skills.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 48;
constexpr int kWard = 22179;
constexpr int kBasic = 10001;
constexpr int kRounds = 3;

std::array<SeerRobot, 2> fixture() {
    const auto pet = [](int id, int move, int speed) {
        return scenario::make_pet(id, "audit fixture", {move, kBasic, kBasic, kBasic, kBasic}, speed, 80, 1200);
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({pet(1, kWard, 200), pet(2, kBasic, 150), empty, empty, empty, empty}),
            SeerRobot({pet(3, kBasic, 100), empty, empty, empty, empty, empty})};
}

void check_ticket(const BattleContext& ctx, int cast_round) {
    const auto& entries = ctx.rule_center_.entries();
    CHECK_EQ(entries.size(), 1u, "live 48 must keep its Ancient immunity ticket");
    const auto& t = entries.front();
    CHECK(t.category == RuleCategory::IMMUNE && t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
              t.tier == static_cast<int>(ImmunityTier::Ancient) && t.anomaly_mask == 0 && !t.soul &&
              t.source_owner == kOwner && t.target == kOwner && t.source_effect_id == kEffect && t.source_slot == -1 &&
              t.scope == EffectScope::ON_STAGE && t.coverage == coverage_all() && t.remaining_counts == 0 &&
              t.register_round == cast_round && t.remaining_rounds == kRounds &&
              !ctx.rule_center_.is_expired(t, ctx.roundCount) && !ctx.rule_center_.has_reflect(kOwner) &&
              !t.condition && !t.pool_mod && !t.anomaly_condition && !t.anomaly_roll,
          "48 is a data-only Ancient immunity window, not a reflection or a counted charge");
}

void pressure(BattleContext& ctx, bool ancient, bool blocked) {
    const int id = abnormal_status_id(ancient ? AbnormalStatusId::Poison : AbnormalStatusId::Paralysis);
    const auto result = ancient ? apply_anomaly_ancient(&ctx, kOwner, id, 2, kFoe)
                                : apply_anomaly(&ctx, kOwner, id, 2, kFoe);
    CHECK_EQ(result, blocked ? ApplyAnomalyResult::TARGET_IMMUNE : ApplyAnomalyResult::SUCCESS,
             "both anomaly channels respect the live Ancient ticket");
    CHECK(ctx.has_active_abnormal_status(kOwner, id) != blocked && !ctx.has_active_abnormal_status(kFoe, id),
          "immunity never reflects a status onto its source");
}

void test_ancient() {
    Source mother(fixture(), 1234u);
    auto& ctx = mother.context();
    check_native(ctx.getPet(kOwner).skills[0], kEffect, {kRounds});
    const int cast_round = ctx.roundCount;
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    submit(mother, kOwner, Action::SelectSkill);
    submit(mother, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the DB ward actually spent PP");
    check_ticket(ctx, cast_round);

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    check_ticket(fork->context(), cast_round);
    parked.matches(fork->context(), "post-cast Ancient checkpoint");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    CHECK(sibling->context().on_stage[kOwner] == 1 && sibling->context().rule_center_.entries().empty(),
          "only the switched branch drops its stage-bound ticket");
    pressure(sibling->context(), true, false);
    parked.matches(ctx, "mother after the unwarded sibling was poisoned");
    parked.matches(fork->context(), "still-warded fork after the sibling switch");

    for (bool ancient : {false, true}) pressure(fork->context(), ancient, true);
    parked.matches(ctx, "probing both defensive channels leaves the mother untouched");
    for (bool ancient : {false, true}) pressure(ctx, ancient, true);
    Checkpoint(ctx).matches(fork->context(), "matching pressures on the exposed rules");
    check_ticket(ctx, cast_round);
    check_ticket(fork->context(), cast_round);

    const auto both = [&](int side) {
        const Checkpoint before(ctx);
        submit(*fork, side, Action::Skip);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, Action::Skip);
        Checkpoint(ctx).matches(fork->context(), "matching replay through immunity expiry");
    };
    for (int i = 1; i < kRounds; ++i) {
        both(kOwner);
        both(kFoe);
        fresh_decision(ctx);
    }
    CHECK_EQ(ctx.roundCount, cast_round + kRounds, "the fork crossed the Ancient expiry boundary");
    pressure(fork->context(), false, false);
    pressure(ctx, false, false);
    Checkpoint(ctx).matches(fork->context(), "unwarded targets take modern status after expiry");
    both(kOwner);
    both(kFoe);
    CHECK(ctx.rule_center_.entries().empty(), "the expired ticket was removed at round cleanup");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ancient();
}
