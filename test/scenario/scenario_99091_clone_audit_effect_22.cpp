// Effect 22: real 36236 [22:100,3] applies three rounds of Modern
// Fatigue. A genuine Modern ward blocks the same DB attack's application.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 36236;
constexpr int kWard = 28169;
constexpr int kBasic = 10037;
constexpr int kFatigue = static_cast<int>(AbnormalStatusId::Fatigue);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 2500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kWard, kBasic, kBasic, kBasic, kBasic}, 100, 100, 2500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 2500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_timer(const BattleContext& ctx, int end) {
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFatigue), end, "22 clone materialized the actual three-round Fatigue timer");
    CHECK(ctx.has_active_abnormal_status(kFoe, kFatigue) && !ctx.has_active_abnormal_status(kOwner, kFatigue),
          "actual Fatigue is active on the target only");
}

int cast(Source& source, bool guarded) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 22, {100, 3});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.must_hit && move.accuracy == 95,
          "use the full real DB attack and exact duration, without editing accuracy");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, guarded ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.is_immune(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kFatigue), guarded,
             "only the actual 28169 control has a Modern ward before the attack");
    const int start = ctx.roundCount;
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).hp() < hp, "red damage and PP show the authentic carrier hit in both cases");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kFatigue;
    }), guarded ? 0 : 1, "only an unwarded genuine attempt applies Modern Fatigue");
    if (guarded) CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFatigue), 0, "the ward blocked the real Fatigue timer");
    else check_timer(ctx, start + 3);
    return start + 3;
}

void test_control() {
    Source guarded(fixture(), 1234u);
    cast(guarded, true);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int end = cast(mother, false);
    const int direct_end = cast(direct, false);
    CHECK_EQ(direct_end, end, "same-seed direct play reached the same original control window");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same applied Fatigue");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_timer(replay, end);
    parked.matches(replay, "the branch copied the actually active condition");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && other.get_abnormal_status_end_round(kFoe, kFatigue) == 0,
          "the alternate branch's new on-stage pet does not inherit the status");
    parked.matches(root, "the alternate branch did not alter the mother's timers");
    parked.matches(replay, "the alternate branch did not alter the replay's timers");
    const Checkpoint switched(other);

    for (bool blocked : {true, true, false}) {
        const int hp = pet(replay, kOwner).hp();
        const int pp = pet(replay, kFoe).skills[1].pp;
        const auto from = replay.tape_.samples().size();
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        before.matches(direct.context(), "the fork could not advance direct play");
        parked.matches(root, "the source is unaffected by branch control and expiry");
        switched.matches(other, "the unblocked reserve branch remained separate");
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, Action::SelectSkill, 1);
        Checkpoint(direct.context()).matches(replay, "real blocked moves, PP, HP, timers, RNG and buckets agree with direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == kBasic;
        }), blocked ? 0 : 1, "Fatigue blocks actual use until its exclusive end");
        CHECK_EQ(pet(replay, kFoe).skills[1].pp, pp - (blocked ? 0 : 1), "only the actual restored action spends PP");
        CHECK(blocked ? pet(replay, kOwner).hp() == hp : pet(replay, kOwner).hp() < hp,
              "the genuine foe attack deals damage again after expiration");
        CHECK_EQ(replay.has_active_abnormal_status(kFoe, kFatigue), replay.roundCount < end,
                 "the three-round applied timer expires on the original boundary");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_control();
}
