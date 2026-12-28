// Effect 152: full 24410 [152:3,100,0] registers an actual opponent
// attribute-use listener, not an attack-hit trigger. Preserve its TEAM lifetime.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 24410, kAttr = 20017, kBasic = 10037;
constexpr int kParalysis = static_cast<int>(AbnormalStatusId::Paralysis), kRounds = 3;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3800);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 4000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kAttr, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool listener(const BattleContext& ctx, int start) {
    return std::ranges::any_of(ctx.event_center_.watchers(), [&](const auto& item) {
        const auto& w = item.second;
        return w.type == EventType::EVENT_SKILL_USED && w.owner == kOwner && w.scope_ == WatcherScope::TEAM &&
               w.register_round == start && w.duration_rounds == kRounds && !w.once && w.clone_copyable;
    });
}

void prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 152, {kRounds, 100, kParalysis});
    check_native(pet(ctx, kFoe).skills[0], 4, {4, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit && move.priority == 0,
          "the full original 24410 retains its native DB clause and authentic hit rules");
    const int start = ctx.roundCount, pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && listener(ctx, start) && !ctx.has_any_active_abnormal_status(kFoe),
          "the genuine cast spent PP and armed the real listener, but left the idle opponent untouched");
}

void play(auto& battle, int slot, bool applied, bool blocked, bool switch_owner = false) {
    const auto& ctx = battle.context();
    const int round = ctx.roundCount;
    const int pp = pet(ctx, kFoe).skills[slot].pp;
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, switch_owner ? Action::ChoosePet : Action::Skip, switch_owner ? 1 : 0);
    submit(battle, kFoe, Action::SelectSkill, slot);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kFoe).skills[slot].pp, pp - int(!blocked), "true Paralysis gates actual PP use; completed probes pay PP");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kParalysis;
    }), applied ? 1 : 0, "only a true opposing attribute use inside the original listener lifetime applies paralysis");
    if (applied) CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kParalysis), round + 2, "the genuine status keeps its original duration");
    if (!applied && !blocked) CHECK(!ctx.has_any_active_abnormal_status(kFoe), "an ordinary hit or expired-window attribute doesn't apply a status");
}

void test_listener() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both original casts reached the same live team-listener decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(listener(replay, start), "152 clone materialized the original live TEAM attribute-use listener");
    parked.matches(replay, "the original watcher and the entire DB-cast decision survived cloning");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    play(*sibling, 0, true, false, true);
    CHECK(other.on_stage[kOwner] == 1 && listener(other, start), "the genuine TEAM listener survives its caster's switch and applies only in its branch");
    parked.matches(root, "switching the sibling and applying Paralysis did not alter the original battle");
    parked.matches(replay, "the alternate real attribute use did not advance the replay");
    const Checkpoint switched(other);

    for (const auto [slot, applied, blocked] : std::array<std::array<int, 3>, 4>{{{1, 0, 0}, {0, 1, 0}, {1, 0, 1}, {0, 0, 0}}}) {
        const Checkpoint control(direct.context());
        play(*fork, slot, applied, blocked);
        control.matches(direct.context(), "the cloned continuation cannot advance independent direct play");
        parked.matches(root, "new actions and listener expiry do not affect the original parked decision");
        switched.matches(other, "only the isolated branch changed active owner and target status");
        play(direct, slot, applied, blocked);
        Checkpoint(direct.context()).matches(replay, "actual PP, statuses, HP, stages, effects, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    }
    CHECK(!listener(replay, start), "the original entry actually expires after its original number of rounds");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_listener();
}
