// Effect 573: full 24587 [585,60,573] grants actual stages and a live
// boost-loss watcher. Both real clearing and absorption can deliver Sleep.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 24587, kClear = 10998, kTransfer = 18344, kBoost = 20010, kBasic = 10037;
constexpr int kSleep = static_cast<int>(AbnormalStatusId::Sleep);

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBoost, kBasic, kBasic, kBasic}, 220, 100, 4200);
    owner.hp() -= 600;
    const auto foe = scenario::make_pet(2, "audit fixture", {kClear, kTransfer, kBasic, kBasic, kBasic}, 100, 100, 4200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool boosted(const BattleContext& ctx, int side) {
    return std::ranges::any_of(ctx.ability_levels[side], [](int level) { return level > 0; });
}

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.priority == 0 && move.accuracy == 100 &&
              move.must_hit && hit.size() == 3, "use the complete 24587 carrier and original move rules");
    const auto clause = [&](int index, int id, std::vector<int> ints) {
        const auto& e = hit[index].effect;
        CHECK(e.id == id && e.args.owned_int_args == ints && !e.args.extra && !Skills::is_parsed_unit_effect(e) &&
                  EffectFactory::is_clone_audited(e), "retain the actual audited DB clause " << id);
    };
    clause(0, 585, {kOwner, kFoe, 1, 1, 1, 1, 1, 1});
    clause(1, 60, {kOwner, kFoe, 3, 150});
    clause(2, 573, {kOwner, kFoe, 3, 100, kSleep, 2});
    check_native(pet(ctx, kFoe).skills[0], 33, {});
    check_native(pet(ctx, kFoe).skills[1], 85, {});
}

void check_listener(const BattleContext& ctx, int start) {
    CHECK(std::ranges::any_of(ctx.event_center_.watchers(), [&](const auto& item) {
        const auto& watcher = item.second;
        return watcher.type == EventType::EVENT_STAT_BOOSTS_LOST && watcher.owner == kOwner &&
               watcher.register_round == start && watcher.duration_rounds == 3 && !watcher.once &&
               watcher.scope_ == WatcherScope::TEAM && watcher.clone_copyable;
    }), "573 clone materialized the original live audited TEAM boost-loss watcher");
}

void prepare(Source& battle) {
    const auto& ctx = battle.context();
    check_carrier(ctx);
    const auto& move = pet(ctx, kOwner).skills[0];
    const int pp = move.pp;
    const int start = ctx.roundCount;
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && std::ranges::all_of(ctx.ability_levels[kOwner], [](int level) { return level == 1; }),
          "the true cast paid PP and its original 585 clause boosted all six stages");
    check_listener(ctx, start);
}

void lose_boosts(auto& battle, int foe_slot, bool expect_sleep) {
    const auto& ctx = battle.context();
    CHECK(boosted(ctx, kOwner), "a real positive stage is present to be lost");
    const int round = ctx.roundCount;
    const int pp = pet(ctx, kFoe).skills[foe_slot].pp;
    const int hp = pet(ctx, kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::Skip);
    submit(battle, kFoe, Action::SelectSkill, foe_slot);
    fresh_decision(ctx);
    CHECK(!boosted(ctx, kOwner) && pet(ctx, kOwner).hp() < hp && pet(ctx, kFoe).skills[foe_slot].pp == pp - 1,
          "the authentic clear or absorption attack spent PP, really hit and removed the positive stages");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kOwner && e.stat_loss_kind >= 0;
    }), 1, "one actual boost-loss event belongs to this target");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kSleep;
    }), expect_sleep ? 1 : 0, "573 copied the actual live watcher and responded to the genuine boost loss");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kSleep), expect_sleep ? round + 2 : 0,
             "the watcher uses its original exact Sleep duration only inside the registered window");
}

void test_watcher() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both real casts produced the same original live boost-loss decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_listener(replay, root.roundCount - 1);
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    lose_boosts(*sibling, 1, true);
    CHECK(boosted(other, kFoe) && !boosted(other, kOwner), "the genuine absorption sibling, not the clear, transferred the original stages to its recipient");
    parked.matches(root, "the alternate absorption did not alter the parked source's stages or target");
    parked.matches(replay, "the alternate absorption did not advance the other cloned decision");
    const Checkpoint switched(other);

    const auto matched = [&](auto play) {
        const Checkpoint control(direct.context());
        play(*fork);
        control.matches(direct.context(), "the replay does not advance independent direct play");
        parked.matches(root, "genuine losses, status application and expiry do not consume the parked listener");
        switched.matches(other, "the separate absorption result stayed unchanged");
        play(direct);
        Checkpoint(direct.context()).matches(replay, "real HP, PP, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "actual raw timers agree");
    };
    matched([](auto& battle) { lose_boosts(battle, 0, true); });
    matched([](auto& battle) {
        const auto& ctx = battle.context();
        const int pp = pet(ctx, kFoe).skills[2].pp;
        submit(battle, kOwner, Action::SelectSkill, 1);
        submit(battle, kFoe, Action::SelectSkill, 2);
        fresh_decision(ctx);
        CHECK(boosted(ctx, kOwner) && pet(ctx, kFoe).skills[2].pp == pp,
              "actual Sleep denied the selected opposing attack while genuine Swords Dance restored a positive stage");
    });
    matched([](auto& battle) { lose_boosts(battle, 0, false); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_watcher();
}
