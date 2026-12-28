// Effect 733: real 17126 [733:6] reverses genuine negative stages. Only
// a successful reversal applies Fear, while existing positive stages stay.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 17126;
constexpr int kBasic = 10037;
constexpr int kGrowl = 20002;
constexpr int kAgility = 20017;
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAgility, kBasic, kBasic, kBasic}, 200, 100, 3000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kGrowl, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int fear_events(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kFear;
    });
}

void check_fear(const BattleContext& ctx, int end) {
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFear), end, "733 clone materialized the actual reversal-triggered Fear timer");
    CHECK(ctx.has_active_abnormal_status(kFoe, kFear), "the reaction is a live Fear, not a cosmetic status record");
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], 1, "the negative Attack stage reversed to positive one");
    CHECK_EQ(ctx.ability_levels[kOwner][kSpeed], 2, "the already-positive Speed stage was untouched");
}

int prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 733, {kFear});
    check_native(pet(ctx, kOwner).skills[1], 4, {kSpeed, 100, 2});
    check_native(pet(ctx, kFoe).skills[0], 5, {kAttack, 100, -1});
    CHECK(move.id == kMove && move.priority == 2 && move.accuracy == 100 && !move.must_hit,
          "the full original 17126 attack retains its accuracy, priority and effect");
    submit(source, kOwner, Action::SelectSkill, 1);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.ability_levels[kOwner][kAttack] == -1 && ctx.ability_levels[kOwner][kSpeed] == 2,
          "actual Growl and Agility established both signed stage slots");
    const int start = ctx.roundCount;
    const int hp = pet(ctx, kFoe).hp();
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && move.pp == pp - 1, "the actual carrier attack landed and spent PP");
    CHECK_EQ(fear_events(ctx, from), 1, "the successful reversal applied Fear exactly once");
    check_fear(ctx, start + 2);
    return start + 2;
}

void test_reversal() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int end = prepare(mother);
    CHECK_EQ(prepare(direct), end, "both real battles reach the same Fear deadline");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent play reached the same post-reversal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_fear(replay, end);
    parked.matches(replay, "both the stage and its resulting Fear survived cloning");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && other.get_abnormal_status_end_round(kFoe, kFear) == 0,
          "the replacement foe did not inherit Fear");
    parked.matches(root, "sibling switch did not clear the mother");
    parked.matches(replay, "sibling switch did not clear the other fork");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe) {
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        before.matches(direct.context(), "branch inputs do not advance the direct control");
        parked.matches(root, "the source retained its reversed stage and original Fear timer");
        switched.matches(other, "only the replay received these actions");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe);
        Checkpoint(direct.context()).matches(replay, "direct play matches real HP, PP, levels, timers, RNG and events");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly slots agree");
    };
    auto from = replay.tape_.samples().size();
    both(Action::SelectSkill, Action::Skip);
    CHECK(replay.roundCount == end && !replay.has_active_abnormal_status(kFoe, kFear), "no negative stage means the same attack did not renew Fear");
    CHECK_EQ(fear_events(replay, from), 0, "no new Fear event without reversal");
    for (int level : {0, -1}) {
        both(Action::Skip, Action::SelectSkill);
        CHECK_EQ(replay.ability_levels[kOwner][kAttack], level, "after Fear ends the actual foe can stack fresh Growl drops");
    }
    const int renew = replay.roundCount;
    from = replay.tape_.samples().size();
    both(Action::SelectSkill, Action::Skip);
    check_fear(replay, renew + 2);
    CHECK_EQ(fear_events(replay, from), 1, "a new genuine reversal applies a new Fear timer");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_reversal();
}
