// Effect 191: SQLite move 22240 [191:3]; scenario_057 C4 establishes the
// modern/ancient channel split. Fork with both real RuleCenter tickets live.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kWard = 22240;
constexpr int kBasic = 10001;
constexpr int kId = 191;
constexpr int kWindow = 3;

std::array<SeerRobot, 2> fixture() {
    const auto party = [](int id, int move, int speed) {
        return scenario::make_pet(id, "audit fixture", {move, kBasic, kBasic, kBasic, kBasic}, speed, 100, 600);
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({party(1, kWard, 200), party(2, kBasic, 150), empty, empty, empty, empty}),
            SeerRobot({party(3, kBasic, 100), empty, empty, empty, empty, empty})};
}

void check_live_tickets(const BattleContext& ctx, int start) {
    const auto& entries = ctx.rule_center_.entries();
    CHECK_EQ(entries.size(), 2u, "live 191 must keep both its immunity and reflection tickets");
    int immunities = 0, reflections = 0;
    for (const auto& t : entries) {
        CHECK(t.source_effect_id == kId && t.source_owner == kOwner && t.target == kOwner &&
                  t.source_slot == -1 && t.scope == EffectScope::ON_STAGE && t.remaining_counts == 0 &&
                  !t.condition && !t.pool_mod && !t.anomaly_condition && !t.anomaly_roll,
              "191 ticket retains its data-only ownership");
        if (t.category == RuleCategory::IMMUNE) {
            ++immunities;
            CHECK(t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
                      t.tier == static_cast<int>(ImmunityTier::Modern) && t.anomaly_mask == 0 && !t.soul &&
                      t.coverage == coverage_all() && t.register_round == start && t.remaining_rounds == kWindow &&
                      !ctx.rule_center_.is_expired(t, ctx.roundCount),
                  "modern all-status immunity uses an absolute window");
        } else if (t.category == RuleCategory::REFLECT) {
            ++reflections;
            // REFLECT ticks down; is_expired compares an absolute IMMUNE window instead.
            CHECK(t.remaining_rounds > 0 && t.remaining_rounds == kWindow - (ctx.roundCount - start),
                  "reflection ticks independently");
        }
    }
    CHECK(immunities == 1 && reflections == 1, "one distinct ticket of each kind");
}

void modern_pressure(BattleContext& ctx, bool warded) {
    const int id = abnormal_status_id(warded ? AbnormalStatusId::Paralysis : AbnormalStatusId::Burn);
    const auto result = apply_anomaly(&ctx, kOwner, id, 2, kFoe);
    CHECK_EQ(result, warded ? ApplyAnomalyResult::REFLECTED : ApplyAnomalyResult::SUCCESS,
             "the target of a modern anomaly changes when the ward expires");
    CHECK(ctx.has_active_abnormal_status(warded ? kFoe : kOwner, id) &&
              !ctx.has_active_abnormal_status(warded ? kOwner : kFoe, id),
          "the anomaly and its end round are on exactly the intended pet");
}

void test_reflect() {
    Source mother(fixture(), 1234u);
    auto& ctx = mother.context();
    check_native(ctx.getPet(kOwner).skills[0], kId, {kWindow});
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int start = ctx.roundCount;
    submit(mother, kOwner, Action::SelectSkill);
    submit(mother, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the real ward cast spent PP");
    check_live_tickets(ctx, start);

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    check_live_tickets(fork->context(), start);
    parked.matches(fork->context(), "ward checkpoint");

    auto sibling = mother.clone();
    auto& different = sibling->context();
    const int poison = abnormal_status_id(AbnormalStatusId::Poison);
    CHECK_EQ(apply_anomaly_ancient(&different, kOwner, poison, 2, kFoe), ApplyAnomalyResult::SUCCESS,
             "ancient pressure penetrates modern immunity and never reflects");
    CHECK(different.has_active_abnormal_status(kOwner, poison) && !different.has_active_abnormal_status(kFoe, poison),
          "ancient poison attaches to the original target only");
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    CHECK(different.on_stage[kOwner] == 1 && different.rule_center_.entries().empty(),
          "switching loses both stage tickets, but only in the switched battle");
    parked.matches(ctx, "mother after ancient pressure and sibling switch");
    parked.matches(fork->context(), "other fork after ancient pressure and sibling switch");

    const auto tape_begin = ctx.tape_.samples().size();
    modern_pressure(fork->context(), true);
    parked.matches(ctx, "reflecting in the fork leaves the mother untouched");
    modern_pressure(ctx, true);
    Checkpoint(ctx).matches(fork->context(), "matched modern reflection");
    const auto both = [&](int side) {
        const Checkpoint before(ctx);
        submit(*fork, side, Action::Skip);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, Action::Skip);
        Checkpoint(ctx).matches(fork->context(), "matching replay through the window");
    };
    both(kOwner);
    both(kFoe);
    std::vector<EventType> reflection_events;
    const int paralysis = abnormal_status_id(AbnormalStatusId::Paralysis);
    for (std::size_t i = tape_begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.amount != paralysis) continue;
            if (e.type == EventType::EVENT_ANOMALY_IMMUNED && e.actor == kFoe && e.target == kOwner) {
                reflection_events.push_back(e.type);
            }
            if (e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe) {
                reflection_events.push_back(e.type);
            }
        }
    }
    CHECK((reflection_events == std::vector{EventType::EVENT_ANOMALY_IMMUNED, EventType::EVENT_ANOMALY_APPLIED}),
          "only the original application is immuned, then the reflected application is delivered");
    check_live_tickets(ctx, start);
    both(kOwner);
    both(kFoe);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, start + kWindow, "both branches crossed the expiry boundary");
    CHECK(!ctx.rule_center_.has_reflect(kOwner) &&
              std::ranges::none_of(ctx.rule_center_.entries(), [&](const RuleTicket& t) {
                  return t.source_effect_id == kId && !ctx.rule_center_.is_expired(t, ctx.roundCount);
              }), "both tickets are inactive at the expiry boundary");
    modern_pressure(fork->context(), false);
    modern_pressure(ctx, false);
    Checkpoint(ctx).matches(fork->context(), "identical unwarded modern pressure");
    both(kOwner);
    both(kFoe);
    CHECK(ctx.rule_center_.entries().empty(), "round cleanup removes the expired immunity ticket");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_reflect();
}
