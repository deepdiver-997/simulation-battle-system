// Effect 765: real 26250 [765:3] listens for actual positive stage
// changes and reverts them. It preserves the original apply-then-rollback behavior.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 26250, kAttack = 20010, kAgility = 20017, kBasic = 10037;
constexpr int kAttackSlot = 0, kSpeedSlot = 4, kRounds = 3;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 220, 100, 4000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 4000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kAttack, kAgility, kBasic, kBasic, kBasic}, 100, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool listener(const BattleContext& ctx, int start) {
    return std::ranges::any_of(ctx.event_center_.watchers(), [&](const auto& item) {
        const auto& w = item.second;
        return w.type == EventType::EVENT_STAT_CHANGED && w.owner == kOwner && w.scope_ == WatcherScope::TEAM &&
               w.register_round == start && w.duration_rounds == kRounds && !w.once && w.clone_copyable;
    });
}

void step(auto& battle, Action action, int foe_slot, bool reverted, int selected = 0) {
    const auto& ctx = battle.context();
    const auto from = ctx.tape_.samples().size();
    const int pp = pet(ctx, kFoe).skills[foe_slot].pp;
    const int stat = foe_slot == 0 ? kAttackSlot : kSpeedSlot;
    const int start = ctx.ability_levels[kFoe][stat];
    submit(battle, kOwner, action, selected);
    submit(battle, kFoe, Action::SelectSkill, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kFoe).skills[foe_slot].pp, pp - 1, "the real opposing buff was used and spent its original PP");
    std::vector<int> deltas;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == stat) deltas.push_back(e.level_delta);
        }
    }
    CHECK((deltas == (reverted ? std::vector{2, -2} : std::vector{2})),
          "the existing real watcher publishes a positive delta and its rollback rather than suppressing the original event");
    CHECK_EQ(ctx.ability_levels[kFoe][stat], start + (reverted ? 0 : 2), "the actual positive stage is rolled back only when the original watcher is live");
}

int prepare(Source& battle) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 765, {kRounds});
    check_native(pet(ctx, kFoe).skills[0], 4, {kAttackSlot, 100, 2});
    check_native(pet(ctx, kFoe).skills[1], 4, {kSpeedSlot, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && !move.must_hit && move.priority == 0,
          "the full authentic 26250 has its unmodified native hit rules");
    const int start = ctx.roundCount, pp = move.pp;
    step(battle, Action::SelectSkill, 0, true);
    CHECK(move.pp == pp - 1 && listener(ctx, start), "the genuine cast spent PP and registered the original audited boost rollback listener");
    return start;
}

void test_rollback() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int start = prepare(mother), direct_start = prepare(direct);
    CHECK_EQ(direct_start, start, "both genuine duels armed their actual boost rollback at the same round");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the real armed decision is identical in two independent games");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(listener(replay, start), "765 clone materialized the actual live boost-rollback watcher");
    parked.matches(replay, "clone retained the original stage rollback and delivered events");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    step(*sibling, Action::ChoosePet, 1, true, 1);
    CHECK(other.on_stage[kOwner] == 1 && listener(other, start), "the audited TEAM callback survives the actual isolated owner's switch");
    parked.matches(root, "a different genuine stat change and owner did not advance the original");
    parked.matches(replay, "the side branch's real rollback did not advance main replay");
    const Checkpoint switched(other);

    for (const auto [slot, rollback] : std::array<std::pair<int, bool>, 3>{{{0, true}, {1, true}, {0, false}}}) {
        const Checkpoint control(direct.context());
        step(*fork, Action::Skip, slot, rollback);
        control.matches(direct.context(), "replay cannot advance independent direct play");
        parked.matches(root, "later stat changes did not consume the original live callback");
        switched.matches(other, "the alternate caster and real rollback stayed independent");
        step(direct, Action::Skip, slot, rollback);
        Checkpoint(direct.context()).matches(replay, "actual stages, PP, HP, buckets, RNG and delivered tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
    CHECK(!listener(replay, start), "the true owner listener expires rather than rolling back a later boost indefinitely");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_rollback();
}
