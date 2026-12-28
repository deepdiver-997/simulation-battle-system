// Effect 164: real 22302 [164:3,100,5] leaves a TEAM watcher that
// applies Frostbite when the owner takes damage. Clone before the hit.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 22302;
constexpr int kBasic = 10037;
constexpr int kAttribute = 20017;
constexpr int kWindow = 3;
constexpr int kStatus = static_cast<int>(AbnormalStatusId::Frostbite);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 2500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kAttribute, kBasic, kBasic, kBasic}, 100, 100, 2500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[0]; }

void check_watcher(const BattleContext& ctx, int start) {
    const auto& watchers = ctx.event_center_.watchers();
    CHECK_EQ(watchers.size(), 1u, "164 clone materialized its live take-damage watcher in event_center_");
    const auto& w = watchers.begin()->second;
    CHECK(w.type == EventType::EVENT_TAKE_DAMAGE && w.owner == kOwner && w.scope_ == WatcherScope::TEAM &&
              w.register_round == start && w.duration_rounds == kWindow && !w.once && w.valid_id_ == 0 &&
              w.source_effect_id == 0 && w.clone_copyable && w.fn && *w.fn && ctx.roundCount < start + kWindow,
          "the audited callback keeps the original live TEAM metadata");
}

int prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 164, {kWindow, 100, kStatus});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit,
          "22302 is the full real DB carrier with its original match rule");
    check_native(pet(ctx, kFoe).skills[1], 4, {static_cast<int>(NumericalPropertyIndex::SPEED), 100, 2});
    const int start = ctx.roundCount;
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && ctx.roundCount == start + 1, "the real carrier cast before the next decision");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kStatus), 0, "no anomaly is preloaded");
    check_watcher(ctx, start);
    return start;
}

int frostbite_events(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kStatus;
    });
}

void test_reaction() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int start = prepare(mother);
    CHECK_EQ(prepare(direct), start, "direct play created the same live observer");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same post-cast decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_watcher(replay, start);
    parked.matches(replay, "the branch preserved the live damage reaction");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto old_from = other.tape_.samples().size();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill, 1);
    fresh_decision(other);
    CHECK_EQ(other.ability_levels[kFoe][static_cast<int>(NumericalPropertyIndex::SPEED)], 2,
             "the sibling's real attribute move ran without hitting the owner");
    CHECK_EQ(frostbite_events(other, old_from), 0, "a foe use alone cannot fire the damage observer");
    check_watcher(other, start);
    parked.matches(root, "the sibling did not advance the original fight");
    parked.matches(replay, "the sibling did not advance the hit branch");
    const Checkpoint sibling_parked(other);

    const auto both = [&](Action foe) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        control.matches(direct.context(), "fork inputs did not advance direct play");
        parked.matches(root, "dispatch did not advance the parked source");
        check_watcher(root, start);
        CHECK_EQ(root.get_abnormal_status_end_round(kFoe, kStatus), 0, "the copied callback never wrote into its source");
        sibling_parked.matches(other, "the attribute branch stayed independent");
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, foe);
        Checkpoint(direct.context()).matches(replay, "same-seed follow-up matches HP, PP, status, buckets, RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    const auto hit = [&] {
        const int hp = pet(replay, kOwner).hp();
        const int pp = pet(replay, kFoe).skills[0].pp;
        const auto from = replay.tape_.samples().size();
        both(Action::SelectSkill);
        CHECK(pet(replay, kOwner).hp() < hp && pet(replay, kFoe).skills[0].pp == pp - 1,
              "actual damaging pressure reached the owner and spent opposing PP");
        CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner && e.amount > 0 &&
                   e.damage_kind == static_cast<int>(DamageKind::NORMAL);
        }), 1, "one genuine red damage event drove the watcher dispatch");
        return from;
    };
    CHECK_EQ(frostbite_events(replay, hit()), 1, "the copied observer applied Frostbite once to the foe");
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kStatus), start + 3, "the application retains its original two-round timer");
    CHECK(replay.has_active_abnormal_status(kFoe, kStatus), "Frostbite is live after the hit round");
    check_watcher(replay, start);
    check_watcher(direct.context(), start);
    both(Action::Skip);
    CHECK_EQ(replay.roundCount, start + kWindow, "the next fresh decision is outside both windows");
    CHECK(!replay.has_active_abnormal_status(kFoe, kStatus), "the old anomaly is inactive at the end round");
    CHECK_EQ(frostbite_events(replay, hit()), 0, "the same red hit cannot reapply after expiration");
    CHECK(replay.event_center_.watchers().empty() && direct.context().event_center_.watchers().empty(),
          "cleanup physically retired the expired watcher in both live branches");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_reaction();
}
