// Effect 1221: original 28790 [1221:1] reverses a real drop and grants
// a one-use Modern ward, tested by two genuine 36236 Fatigue attempts.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 28790, kGrowl = 20002, kControl = 36236, kBasic = 10037;
constexpr int kAttack = 0, kFatigue = static_cast<int>(AbnormalStatusId::Fatigue);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 3500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kGrowl, kControl, kBasic, kBasic, kBasic}, 100, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const RuleTicket* ward(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.immunity_alias == 1221 && t.source_owner == kOwner && !ctx.rule_center_.is_expired(t, ctx.roundCount)) return &t;
    }
    return nullptr;
}

void check_ward(const BattleContext& ctx) {
    const auto* ticket = ward(ctx);
    CHECK(ticket, "1221 clone materialized the original reversal-triggered Modern ward");
    CHECK(ticket->category == RuleCategory::IMMUNE && ticket->subtype == static_cast<int>(ImmunityType::ANOMALY) &&
              ticket->tier == static_cast<int>(ImmunityTier::Modern) && ticket->target == kOwner &&
              ticket->scope == EffectScope::ON_STAGE && ticket->remaining_rounds == 0 && ticket->remaining_counts == 1 &&
              !ticket->anomaly_condition && !ticket->anomaly_roll,
          "the existing ticket is a data-only one-use ward, not a duration window");
}

void prepare(Source& source, bool drop) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1221, {1});
    check_native(pet(ctx, kFoe).skills[0], 5, {kAttack, 100, -1});
    check_native(pet(ctx, kFoe).skills[1], 22, {100, 3});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 95 && move.must_hit,
          "the original complete DB attribute carrier keeps its actual hit rules");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, drop ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], drop ? -1 : 0, "actual Growl created only the requested reversal condition");
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the authentic attribute action spent PP in both cases");
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], drop ? 1 : 0, "only a real drop can be reversed");
    if (drop) check_ward(ctx);
    else CHECK(!ward(ctx), "no reversal means no ward from the same genuine move");
}

void probe(auto& battle, bool guarded) {
    const auto& ctx = battle.context();
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx, kOwner).hp();
    const int pp = pet(ctx, kFoe).skills[1].pp;
    const int start = ctx.roundCount;
    submit(battle, kOwner, Action::Skip);
    submit(battle, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    CHECK(pet(ctx, kOwner).hp() < hp && pet(ctx, kFoe).skills[1].pp == pp - 1,
          "both actual attacks pay PP and deal real red damage independent of the ward");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kFoe && e.target == kOwner && e.amount == kFatigue;
    }), guarded ? 0 : 1, "only the first protected attempt is stopped; real Fatigue lands unwarded");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kOwner, kFatigue), guarded ? 0 : start + 3,
             "the real Modern ward blocks the raw status timer exactly once");
    CHECK(!ward(ctx), "the one-use ward is not active after the attempted application");
}

void test_ward() {
    Source negative(fixture(), 1234u);
    prepare(negative, false);
    probe(negative, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both games reached the original actual reversal and live ward");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ward(replay);
    parked.matches(replay, "the original ward survives materialization of a real round decision");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !ward(other), "only the sibling switched away from the in-stage ward");
    probe(*sibling, false);
    parked.matches(root, "the alternate pet's actual fatigue did not consume the parked ward");
    parked.matches(replay, "the alternate pet's actual fatigue did not affect replay");
    const Checkpoint switched(other);

    for (bool guard : {true, false}) {
        const Checkpoint control(direct.context());
        probe(*fork, guard);
        control.matches(direct.context(), "the replay does not advance the independent game");
        parked.matches(root, "the original ward and original target stay parked");
        switched.matches(other, "the other target remains independently afflicted");
        probe(direct, guard);
        Checkpoint(direct.context()).matches(replay, "real attack HP, stages, PP, tickets, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timer arrays agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ward();
}
