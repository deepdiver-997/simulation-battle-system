// Effect 11: real 24951 [11:100] applies Ancient Poison despite a
// genuine Modern ward. Copy the actual timer and follow its HP ticks.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 24951;
constexpr int kWard = 28169;
constexpr int kBasic = 10037;
constexpr int kPoison = static_cast<int>(AbnormalStatusId::Poison);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3200);
    const auto foe = scenario::make_pet(2, "audit fixture", {kWard, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3200);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 3200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const RuleTicket* ward(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) if (t.source_effect_id == 1440) return &t;
    return nullptr;
}

void check_timer(const BattleContext& ctx, int end) {
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kPoison), end, "11 clone materialized the original Ancient Poison timer");
    CHECK(ctx.has_active_abnormal_status(kFoe, kPoison) && !ctx.has_active_abnormal_status(kOwner, kPoison),
          "the true poison is active on the targeted pet only");
}

int cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 11, {100});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100,
          "the complete real DB carrier uses its unchanged guaranteed hit and status chance");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ward(ctx) && ward(ctx)->remaining_counts == 1 &&
              ctx.is_immune(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kPoison),
          "actual 28169 generated a one-use Modern ward before poison pressure");
    const int start = ctx.roundCount;
    const int hp = pet(ctx, kFoe).hp();
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).hp() == hp,
          "the real attribute move spent PP; a skipped foe has no action-start Poison tick yet");
    CHECK(ward(ctx) && ward(ctx)->remaining_counts == 1, "the Ancient channel did not consume the Modern ward");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kPoison;
    }), 1, "one actual Poison application succeeded despite genuine Modern protection");
    check_timer(ctx, start + 2);
    return start + 2;
}

void test_poison() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int end = cast(mother);
    const int direct_end = cast(direct);
    CHECK_EQ(direct_end, end, "same-seed direct play reached the same Ancient timer");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the genuine status and untouched Modern ward match direct play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_timer(replay, end);
    parked.matches(replay, "the branch retained the poison clock and unchanged immunity charges");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && pet(other, kFoe).hp() == 3200 && other.get_abnormal_status_end_round(kFoe, kPoison) == 0,
          "a genuine replacement foe did not inherit the status or take its tick");
    parked.matches(root, "sibling switch did not remove the original status");
    parked.matches(replay, "sibling switch did not remove replay's status");
    const Checkpoint switched(other);

    for (bool live : {true, false}) {
        const int hp = pet(replay, kFoe).hp();
        const auto from = replay.tape_.samples().size();
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        control.matches(direct.context(), "fork expiry did not advance the same-seed control");
        parked.matches(root, "the source did not acquire future poison damage or expiry");
        switched.matches(other, "the replacement stays independent");
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, Action::SelectSkill, 1);
        Checkpoint(direct.context()).matches(replay, "direct play matches actual Poison HP ticks, expiry, RNG, PP and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(hp - pet(replay, kFoe).hp(), live ? 400 : 0,
                 "the actual opposing attack's action-start tick lost exactly one eighth of max HP only while live");
        CHECK(!replay.has_active_abnormal_status(kFoe, kPoison), "the original end round is exclusive");
        CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_ANOMALY_EXPIRED && e.target == kFoe && e.amount == kPoison;
        }), live ? 0 : 1, "the following cleanup reports natural Poison expiration exactly once");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_poison();
}
