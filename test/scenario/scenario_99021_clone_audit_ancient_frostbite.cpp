// Effect 14: DB move 12991 (sole [14:100]); Ancient frostbite uses the
// shared fixed two-round timer and inflicts true percent at action start.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 12991;
constexpr int kAgility = 20017;
constexpr int kAncient = 22179;
constexpr int kModern = 22240;
constexpr int kFrost = static_cast<int>(AbnormalStatusId::Frostbite);
constexpr int kMaxHp = 1600;

std::array<SeerRobot, 2> fixture(int ward = kAgility) {
    const auto caster = scenario::make_pet(1, "audit fixture", {kMove, kAgility, kAgility, kAgility, kAgility}, 200, 100, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {ward, kAgility, kAgility, kAgility, kAgility}, 100, 100, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kAgility, kAgility, kAgility, kAgility, kAgility}, 100, 100, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

int events(const BattleContext& ctx, std::size_t from, EventType type) {
    return count_events(ctx, from, [type](const BattleEvent& event) {
        return event.type == type && event.target == kFoe && event.amount == kFrost;
    });
}

void check_frost(const BattleContext& ctx, int end) {
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFrost), end, "the exact Ancient frostbite timer survived cloning");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kOwner, kFrost), 0, "the Ancient status did not reflect");
}

int cast(Source& battle, bool blocked = false) {
    auto& ctx = battle.context();
    const auto& skill = ctx.getPet(kOwner).skills[0];
    check_native(skill, 14, {100});
    CHECK(skill.id == kMove && skill.accuracy == 100, "retain DB move and guaranteed base accuracy");
    const int end = ctx.roundCount + 2;
    const int pp = skill.pp;
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(skill.pp, pp - 1, "the real carrier spent PP");
    check_frost(ctx, blocked ? 0 : end);
    CHECK_EQ(events(ctx, from, EventType::EVENT_ANOMALY_APPLIED), blocked ? 0 : 1, "frostbite applied only without the Ancient ward");
    CHECK_EQ(events(ctx, from, EventType::EVENT_ANOMALY_IMMUNED), blocked ? 1 : 0, "the Ancient ward recorded the block");
    return end;
}

void test_clone() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int end = cast(mother);
    CHECK_EQ(cast(direct), end, "independent battle used the same timer");
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "direct post-frostbite decision");
    auto fork = mother.clone();
    auto& replay = fork->context();
    check_frost(replay, end);
    parked.matches(replay, "active frostbite checkpoint");
    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(sibling->context());
    CHECK_EQ(sibling->context().on_stage[kFoe], 1, "only the sibling switched");
    check_frost(sibling->context(), 0);
    parked.matches(ctx, "switch in sibling cannot clear mother's timer");
    parked.matches(replay, "switch in sibling cannot clear fork's timer");
    const Checkpoint switched(sibling->context());

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(ctx, "the mother did not suffer ticks from the fork");
        switched.matches(sibling->context(), "the switched sibling did not suffer ticks from the fork");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed replay through frostbite and expiry");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "exact timer arrays agree");
    };
    const int before_tick = replay.getPet(kFoe).hp();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK_EQ(replay.getPet(kFoe).hp(), before_tick - kMaxHp / 8, "the live status alone inflicted one action-start loss");
    CHECK_EQ(replay.roundCount, end, "the fork advanced to the exact expiry round");
    const int after_tick = replay.getPet(kFoe).hp();
    const auto from = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK_EQ(replay.getPet(kFoe).hp(), after_tick, "the expired status did not tick again");
    check_frost(replay, 0);
    CHECK_EQ(events(replay, from, EventType::EVENT_ANOMALY_EXPIRED), 1, "one natural expiry cleared the copied slot");
}

void test_wards() {
    for (int ward : {kAncient, kModern}) {
        Source battle(fixture(ward), 1234u);
        auto& ctx = battle.context();
        check_native(ctx.getPet(kFoe).skills[0], ward == kAncient ? 48 : 191, {3});
        submit(battle, kOwner, Action::Skip);
        submit(battle, kFoe, Action::SelectSkill);
        fresh_decision(ctx);
        CHECK(!ctx.rule_center_.entries().empty(), "a real immunity move ran before the frostbite cast");
        cast(battle, ward == kAncient);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
    test_wards();
}
