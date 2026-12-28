// Effect 47: SQLite move 15255 [47:2]; scenario_066 E2 establishes the
// stat-drop immunity window. Use a real audited effect 5 skill as pressure.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kWard = 15255;
constexpr int kGrowl = 20002;
constexpr int kBasic = 10001;
constexpr int kId = 47;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kWindow = 2;

std::array<SeerRobot, 2> fixture() {
    const auto pet = [](int id, int move, int speed) {
        return scenario::make_pet(id, "audit fixture", {move, kBasic, kBasic, kBasic, kBasic}, speed, 100, 800);
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({pet(1, kWard, 200), pet(2, kBasic, 150), empty, empty, empty, empty}),
            SeerRobot({pet(3, kGrowl, 100), empty, empty, empty, empty, empty})};
}

void check_live_ticket(const BattleContext& ctx, int start) {
    const auto& entries = ctx.rule_center_.entries();
    CHECK_EQ(entries.size(), 1u, "live 47 must keep its stat immunity ticket");
    const auto& t = entries.front();
    CHECK(t.category == RuleCategory::IMMUNE && t.subtype == static_cast<int>(ImmunityType::STAT_DROP) &&
              t.source_owner == kOwner && t.target == kOwner && t.source_slot == -1 && t.source_effect_id == kId &&
              t.scope == EffectScope::ON_STAGE && t.coverage == coverage_all() && !t.soul && t.remaining_counts == 0 &&
              t.register_round == start && t.remaining_rounds == kWindow &&
              !ctx.rule_center_.is_expired(t, ctx.roundCount) &&
              !t.condition && !t.pool_mod && !t.anomaly_condition && !t.anomaly_roll,
          "the copied ticket is a data-only on-stage STAT_DROP window");
}

void test_immunity() {
    Source mother(fixture(), 1234u);
    auto& ctx = mother.context();
    check_native(ctx.getPet(kOwner).skills[0], kId, {kWindow});
    check_native(ctx.getPet(kFoe).skills[0], 5, {kAttack, 100, -1});
    const int start = ctx.roundCount;
    const int own_pp = ctx.getPet(kOwner).skills[0].pp;
    const int pressure_pp = ctx.getPet(kFoe).skills[0].pp;
    submit(mother, kOwner, Action::SelectSkill);
    submit(mother, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, own_pp - 1, "the real immunity cast spent PP");
    check_live_ticket(ctx, start);

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    check_live_ticket(fork->context(), start);
    parked.matches(fork->context(), "post-cast immunity checkpoint");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    auto& switched = sibling->context();
    CHECK(switched.on_stage[kOwner] == 1 && switched.rule_center_.entries().empty() &&
              switched.ability_levels[kOwner][kAttack] == -1,
          "switching clears the ticket before the opponent's Growl applies to the reserve");
    parked.matches(ctx, "sibling switched without touching the mother");
    parked.matches(fork->context(), "sibling switched without touching the control fork");

    const auto both = [&](int side, Action action) {
        const Checkpoint before(ctx);
        submit(*fork, side, action);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, action);
        Checkpoint(ctx).matches(fork->context(), "matching replay across stat immunity expiry");
    };
    const auto pressure_round = [&](int casts, int expected) {
        const auto begin = ctx.tape_.samples().size();
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill);
        fresh_decision(ctx);
        CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == kGrowl;
        }), 1, "opponent actually used the stat-drop skill");
        CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner &&
                   e.stat_index == kAttack && e.level_delta == -1;
        }), expected, "stat drop only fires outside the immunity window");
        CHECK_EQ(ctx.getPet(kFoe).skills[0].pp, pressure_pp - casts, "blocked or not, Growl spent PP");
        CHECK_EQ(ctx.ability_levels[kOwner][kAttack], -expected, "actual persisted Attack level");
    };
    pressure_round(1, 0);
    CHECK_EQ(ctx.roundCount, start + kWindow, "stat-drop pressure crossed the expiry boundary");
    pressure_round(2, 1);
    CHECK(ctx.rule_center_.entries().empty(), "expired immunity must not be refreshed by cloning");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_immunity();
}
