// Effect 180: DB move 16131 (sole [180]). The target opens a genuine
// 843 priority window with 28469. Break invalidates the target's round
// epoch; replay shows that the removed window no longer wins move order.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 16131;
constexpr int kPriority = 28469;
constexpr int kBasic = 10037;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 1500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kPriority, kBasic, kBasic, kBasic, kBasic}, 100, 100, 1500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

bool live_priority(const BattleContext& ctx) {
    const auto& nodes = ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kFoe);
    return std::ranges::any_of(nodes, [&](const auto& entry) {
        const auto& node = entry.second;
        return node.getEffectId() == 843 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
               node.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

int breaks(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_BREAK && event.actor == kOwner && event.target == kFoe;
    });
}

void prepare(Source& source) {
    auto& ctx = source.context();
    check_native(ctx.getPet(kOwner).skills[0], 180, {});
    check_native(ctx.getPet(kFoe).skills[0], 843, {4, 2});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(live_priority(ctx), "the foe used the original DB move to open a live 843 window");
}

template <typename Battle>
void break_round(Battle& battle) {
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(battle.context());
}

void check_broken(const BattleContext& ctx, int epoch) {
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch, "the target's incremented break epoch survived clone materialization");
    CHECK(!live_priority(ctx), "the dispelled priority window is not live");
    CHECK_EQ(ctx.skills_effects.active_round_count(kFoe), 0, "cleanup removed the dispelled round node");
}

void test_break() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    auto& ctx = mother.context();
    const int target_epoch = ctx.round_effect_valid_id[kFoe];
    const int owner_epoch = ctx.round_effect_valid_id[kOwner];
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int foe_hp = ctx.getPet(kFoe).hp();
    const Checkpoint pending(ctx);
    pending.matches(direct.context(), "the direct battle established the same live window");
    auto before_break = mother.clone();
    auto intact = mother.clone();
    pending.matches(before_break->context(), "the pre-break fork retained the live window");
    const auto begin = ctx.tape_.samples().size();
    break_round(*before_break);
    pending.matches(ctx, "breaking the window in a fork did not clear the source's window");
    pending.matches(intact->context(), "breaking the window in a fork did not clear a different branch");
    break_round(mother);
    break_round(direct);
    check_broken(ctx, target_epoch + 1);
    CHECK_EQ(ctx.round_effect_valid_id[kOwner], owner_epoch, "only the target's epoch advanced");
    CHECK_EQ(breaks(ctx, begin), 1, "the actual move broke a live round effect once");
    CHECK(ctx.getPet(kFoe).hp() < foe_hp && ctx.getPet(kOwner).skills[0].pp == pp - 1,
          "the DB attack also landed damage and spent PP");

    const Checkpoint broken(ctx);
    broken.matches(direct.context(), "same-seed direct battle executed the same successful break");
    broken.matches(before_break->context(), "breaking from the pre-break clone matches direct play");
    auto fork = mother.clone();
    auto& replay = fork->context();
    check_broken(replay, target_epoch + 1);
    broken.matches(replay, "fork directly after the successful break");

    submit(*intact, kOwner, Action::SelectSkill, 1);
    submit(*intact, kFoe, Action::SelectSkill, 1);
    fresh_decision(intact->context());
    CHECK(intact->context().ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2,
          "the intact branch still gave the slower foe priority on equal-priority attacks");
    broken.matches(ctx, "advancing the intact branch did not change the broken source");
    broken.matches(replay, "advancing the intact branch did not change the broken fork");
    const Checkpoint sibling(intact->context());

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input cannot advance the direct battle");
        broken.matches(ctx, "parked source stayed unchanged during replay");
        sibling.matches(intact->context(), "the intact branch stayed independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed replay after the window was broken");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly slots agree");
        CHECK_EQ(replay.round_effect_valid_id[kFoe], direct.context().round_effect_valid_id[kFoe], "break epochs agree");
    };
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK(replay.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1,
          "without the window the faster caster won the same choice of attacks");
    const auto empty = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK_EQ(breaks(replay, empty), 0, "using the break move with no window did not emit a break");
    check_broken(replay, target_epoch + 1);
}

void test_immune() {
    Source battle(fixture(), 1234u);
    prepare(battle);
    auto& ctx = battle.context();
    const int epoch = ctx.round_effect_valid_id[kFoe];
    CHECK(ctx.grant_immunity(kFoe, ImmunityType::BREAK, coverage_all(), 0, 0, 0, false,
                             EffectScope::ON_STAGE, 1) > 0,
          "a data-only one-use break ward is active before the break move");
    auto from = ctx.tape_.samples().size();
    break_round(battle);
    CHECK(live_priority(ctx), "a real skill hit did not break the warded window");
    CHECK_EQ(breaks(ctx, from), 0, "the immune attempt emitted no break");
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch, "the immune attempt left the epoch unchanged");
    from = ctx.tape_.samples().size();
    break_round(battle);
    CHECK_EQ(breaks(ctx, from), 1, "the next hit broke the window after the one-use ward was consumed");
    check_broken(ctx, epoch + 1);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_break();
    test_immune();
}
