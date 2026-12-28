// Effect 469: real 22162 [469:3,100,6] leaves a live TEAM watcher at
// the fork, where a subsequent attribute use must apply Fear. Real 16337
// [469:1,100,9] separately verifies that a cast-round Petrify outlives the
// one-round watcher. The captured side, chance and status are values.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 16337;
constexpr int kEffect = 469;
constexpr int kWatchRounds = 1;
constexpr int kChance = 100;
constexpr int kPetrify = static_cast<int>(AbnormalStatusId::Petrify);
constexpr int kPetrifyRounds = 2; // Existing random_anomaly_duration() returns 2.
constexpr int kAgility = 20017;
constexpr int kAttack = 10037;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture(int move = kMove) {
    const auto owner = scenario::make_pet(1, "audit caster", {move, kAttack, kAttack, kAttack, kAttack},
                                          200, 100, 3000);
    const auto foe = scenario::make_pet(2, "audit foe", {kAgility, kAttack, kAttack, kAttack, kAttack},
                                        120, 100, 3000);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kAgility, kAttack, kAttack, kAttack, kAttack},
                                            100, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.power == 85 && !skill.must_hit &&
              skill.accuracy == 100 && skill.priority == 2 && skill.maxPP == 15 && skill.carryEffects.empty(),
          "use the entire unchanged DB carrier 16337");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority registers on selection");
    const auto& effect = check_native(skill, kEffect, {kWatchRounds, kChance, kPetrify});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the real HIT branch contains only [469:1,100,9]");
}

void check_retained_watcher(const BattleContext& ctx, int round) {
    const auto& watchers = ctx.event_center_.watchers();
    CHECK_EQ(watchers.size(), 1u, "the inert 469 watcher is still resident at the post-cast decision");
    const auto& watcher = watchers.begin()->second;
    CHECK(watcher.type == EventType::EVENT_SKILL_USED && watcher.owner == kOwner && watcher.scope_ == WatcherScope::TEAM &&
              watcher.register_round == round && watcher.duration_rounds == kWatchRounds && !watcher.once &&
              watcher.clone_copyable && watcher.fn && *watcher.fn,
          "existing Audited metadata allows the value-only watcher to be cloned without changing behavior");
    CHECK_EQ(ctx.roundCount - watcher.register_round, watcher.duration_rounds,
             "the original one-round watcher cannot fire after this decision");
}

void check_timer(const BattleContext& ctx, int end) {
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kPetrify), end,
             "the live 469 Petrify timer survives clone materialization");
    CHECK(ctx.has_active_abnormal_status(kFoe, kPetrify) && !ctx.has_active_abnormal_status(kOwner, kPetrify),
          "actual Petrify is live only on the opposing skill user");
}

void check_display(const Checkpoint& snapshot, const BattleContext& ctx, int end) {
    const auto& states = snapshot.state.at("player1").at("party").at(ctx.on_stage[kFoe]).at("abnormalStates");
    CHECK(std::any_of(states.begin(), states.end(), [&](const auto& e) {
        return e.at("id") == kPetrify && e.at("remaining") == end - ctx.roundCount;
    }), "fullstate shows the remaining time of the actual Petrify slot");
}

int status_events(const BattleContext& ctx, std::size_t begin, EventType type, int actor) {
    return count_events(ctx, begin, [&](const BattleEvent& e) {
        return e.type == type && e.actor == actor && e.target == kFoe && e.amount == kPetrify;
    });
}

int foe_uses(const BattleContext& ctx, std::size_t begin, int skill, bool attribute) {
    return count_events(ctx, begin, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.target == kOwner &&
               e.skill_id == skill && e.used_attribute == attribute;
    });
}

int cast_window(Source& source, bool attribute_probe) {
    auto& ctx = source.context();
    check_carrier(pet(ctx, kOwner).skills[0]);
    const int start = ctx.roundCount;
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const int foe_hp = pet(ctx, kFoe).hp();
    const auto begin = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill, attribute_probe ? 0 : 1);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "the real 16337 established its watcher before the opposing use");
    CHECK_EQ(ctx.roundCount, start + 1, "the cast round finished normally");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "16337 used its original PP");
    CHECK(pet(ctx, kFoe).hp() < foe_hp, "the carrier's red hit landed");
    CHECK_EQ(foe_uses(ctx, begin, attribute_probe ? kAgility : kAttack, attribute_probe), 1,
             "one actual attribute or physical use was supplied to the watcher");
    CHECK_EQ(status_events(ctx, begin, EventType::EVENT_ANOMALY_APPLIED, kOwner), attribute_probe ? 1 : 0,
             "469 applies Petrify exactly once to an attribute user, not to an attack user");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_CONTROLLED && e.actor == kOwner && e.target == kFoe;
    }), attribute_probe ? 1 : 0, "modern application registers control only on the matching use");
    check_retained_watcher(ctx, start);
    if (!attribute_probe) {
        CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kPetrify), 0, "a physical use cannot set the Petrify timer");
        return 0;
    }
    const int end = start + kPetrifyRounds;
    check_timer(ctx, end);
    return end;
}

void test_petrify() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const int end = cast_window(mother, true);
    CHECK_EQ(cast_window(direct, true), end, "same-seed direct play reached the identical Petrify decision");
    auto& root = mother.context();
    const int cast_round = end - kPetrifyRounds;
    const Checkpoint parked(root);
    check_display(parked, root, end);
    parked.matches(direct.context(), "independent post-cast checkpoint agrees");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_timer(replay, end);
    check_retained_watcher(replay, cast_round);
    parked.matches(replay, "the fork retained actual Petrify, not a live watcher");

    auto sibling = mother.clone();
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    submit(*sibling, kOwner, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kFoe], 1, "only the sibling retired the petrified foe");
    CHECK_EQ(switched.get_abnormal_status_end_round(kFoe, kPetrify), 0, "the reserve does not inherit Petrify");
    parked.matches(root, "the sibling's switch did not clear the mother's timer");
    parked.matches(replay, "the sibling's switch did not clear replay's timer");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not advance the mother");
        check_timer(root, end);
        check_retained_watcher(root, cast_round);
        sibling_parked.matches(switched, "the switched sibling stayed independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "independent same-seed FSM agrees after each input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "the raw anomaly slots agree alongside fullstate and tape");
    };

    const int pp = pet(replay, kFoe).skills[1].pp;
    const int hp = pet(replay, kOwner).hp();
    auto begin = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, end, "the first replay round was still controlled until the exact end round");
    CHECK_EQ(foe_uses(replay, begin, kAttack, false), 0, "Petrify prevented real attack execution, not just damage");
    CHECK_EQ(pet(replay, kFoe).skills[1].pp, pp, "the Petrify-blocked action did not pay PP");
    CHECK_EQ(pet(replay, kOwner).hp(), hp, "the Petrify-blocked attack dealt no damage");
    CHECK(!replay.has_active_abnormal_status(kFoe, kPetrify), "Petrify stopped being active at its end round");
    CHECK(replay.event_center_.watchers().empty(), "next-round cleanup physically removed the expired watcher");
    CHECK_EQ(status_events(replay, begin, EventType::EVENT_ANOMALY_APPLIED, kOwner), 0, "no replay reapplication occurred");

    begin = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, end + 1, "at least two real rounds ran after the fork");
    CHECK_EQ(foe_uses(replay, begin, kAttack, false), 1, "after expiry the same real attack executes");
    CHECK_EQ(pet(replay, kFoe).skills[1].pp, pp - 1, "the restored attack spent PP");
    CHECK(pet(replay, kOwner).hp() < hp, "after expiry the foe's attack dealt real red damage");
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kPetrify), 0, "natural cleanup cleared the expired timer");
    CHECK_EQ(status_events(replay, begin, EventType::EVENT_ANOMALY_EXPIRED, -1), 1, "exactly one natural Petrify expiration event");

    begin = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    CHECK_EQ(foe_uses(replay, begin, kAgility, true), 1, "a later real attribute skill is used again");
    CHECK_EQ(status_events(replay, begin, EventType::EVENT_ANOMALY_APPLIED, kOwner), 0,
             "an actual attribute use no longer triggers the expired watcher");
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kPetrify), 0, "the old 469 window cannot reapply the status");
}

constexpr int kFearMove = 22162;
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);
constexpr int kFearWindow = 3;

void check_live(const BattleContext& ctx, int start) {
    const auto& watchers = ctx.event_center_.watchers();
    CHECK_EQ(watchers.size(), 1u, "469 clone materialized the live TEAM watcher in event_center_");
    const auto& watcher = watchers.begin()->second;
    CHECK(watcher.type == EventType::EVENT_SKILL_USED && watcher.owner == kOwner &&
              watcher.scope_ == WatcherScope::TEAM && watcher.register_round == start &&
              watcher.duration_rounds == kFearWindow && watcher.clone_copyable && !watcher.once &&
              watcher.valid_id_ == 0 && watcher.source_effect_id == 0 && watcher.fn && *watcher.fn &&
              ctx.roundCount >= start && ctx.roundCount < start + kFearWindow,
          "the original live listener keeps its scope, epoch, window and dispatch contract");
}

int open_fear_window(Source& source) {
    auto& ctx = source.context();
    const auto& skill = pet(ctx, kOwner).skills[0];
    check_native(skill, kEffect, {kFearWindow, kChance, kFear});
    CHECK(skill.id == kFearMove && skill.type == SkillType::Attribute && skill.must_hit,
          "use the full real 22162 attribute carrier");
    const int start = ctx.roundCount;
    const int pp = skill.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == start + 1 && skill.pp == pp - 1, "22162 was used before the next real decision");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFear), 0, "the follower must produce Fear after cloning");
    check_live(ctx, start);
    return start;
}

void test_live_watcher() {
    Source mother(fixture(kFearMove), kSeed);
    Source direct(fixture(kFearMove), kSeed);
    const int start = open_fear_window(mother);
    CHECK_EQ(open_fear_window(direct), start, "same-seed control opened the same Fear window");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the live watcher decision");
    auto live_fork = mother.clone();
    const auto& replay = live_fork->context();
    check_live(replay, start);
    parked.matches(replay, "the fork preserved the live watcher decision");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill, 1);
    const auto& other = sibling->context();
    fresh_decision(other);
    check_live(other, start);
    CHECK_EQ(other.get_abnormal_status_end_round(kFoe, kFear), 0, "a real physical attack does not trigger Fear");
    CHECK(pet(other, kOwner).hp() < pet(root, kOwner).hp(), "only the sibling received the physical hit");
    parked.matches(root, "the sibling did not advance the source");
    parked.matches(replay, "the sibling did not advance the replay");
    const Checkpoint sibling_parked(other);

    const auto both = [&](Action action) {
        const Checkpoint before(direct.context());
        submit(*live_fork, kOwner, Action::Skip);
        submit(*live_fork, kFoe, action);
        fresh_decision(replay);
        before.matches(direct.context(), "fork inputs did not advance direct play");
        parked.matches(root, "dispatch and expiry did not advance the parked source");
        check_live(root, start);
        CHECK_EQ(root.get_abnormal_status_end_round(kFoe, kFear), 0, "the live callback wrote only into the branch");
        sibling_parked.matches(other, "the other branch stayed independent");
        check_live(other, start);
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, action);
        Checkpoint(direct.context()).matches(replay, "same inputs give the same Fear, PP, damage, RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly slots agree");
    };
    auto from = replay.tape_.samples().size();
    both(Action::SelectSkill);
    CHECK_EQ(foe_uses(replay, from, kAgility, true), 1, "actual attribute use dispatched after clone");
    CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kFear;
    }), 1, "the copied callback applied Fear exactly once");
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kFear), start + 3, "the copied callback created the genuine two-round timer");
    CHECK(replay.has_active_abnormal_status(kFoe, kFear), "Fear is active at the next decision");
    check_live(replay, start);
    check_live(direct.context(), start);

    both(Action::Skip);
    CHECK_EQ(replay.roundCount, start + kFearWindow, "the real listener and Fear have reached their end round");
    CHECK(!replay.has_active_abnormal_status(kFoe, kFear), "Fear is inactive at the exclusive status end");
    from = replay.tape_.samples().size();
    both(Action::SelectSkill);
    CHECK_EQ(foe_uses(replay, from, kAgility, true), 1, "the same attribute use executes after the end round");
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kFear), 0, "the expired listener did not renew Fear");
    CHECK(replay.event_center_.watchers().empty() && direct.context().event_center_.watchers().empty(),
          "expiry physically removed the listener without touching the other branches");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_live_watcher();
    test_petrify();
    Source nonmatching(fixture(), kSeed);
    (void)cast_window(nonmatching, false);
}
