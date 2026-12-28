// Effect 959: real 38468 [959:1] raises all five battle stats only
// when breaking a genuine round window succeeds.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 38468;
constexpr int kWindow = 28469;
constexpr int kBasic = 10037;
constexpr std::array<NumericalPropertyIndex, 5> kStats{
    NumericalPropertyIndex::PHYSICAL_ATTACK, NumericalPropertyIndex::DEFENSE,
    NumericalPropertyIndex::SPECIAL_ATTACK, NumericalPropertyIndex::SPECIAL_DEFENSE,
    NumericalPropertyIndex::SPEED};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kWindow, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_levels(const BattleContext& ctx, int expected) {
    for (auto stat : kStats) {
        CHECK_EQ(ctx.ability_levels[kOwner][static_cast<int>(stat)], expected,
                 "959 clone materialized the five actual stages awarded for breaking a round window");
    }
}

bool live_window(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kFoe), [&](const auto& entry) {
        const auto& node = entry.second;
        return node.getEffectId() == 843 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
               node.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

int break_events(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    });
}

void establish(Source& source) {
    auto& ctx = source.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    check_native(move, 959, {1});
    check_native(ctx.getPet(kFoe).skills[0], 843, {4, 2});
    CHECK(move.id == kMove && move.priority == 3 && move.accuracy == 97 && !move.must_hit,
          "the original DB attack keeps its actual hit and priority stats");
    check_levels(ctx, 0);
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(live_window(ctx), "real 28469 opened its live window");
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const int hp = ctx.getPet(kFoe).hp();
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.getPet(kFoe).hp() < hp && move.pp == pp - 1, "the actual 38468 landed and spent PP");
    CHECK(!live_window(ctx) && ctx.round_effect_valid_id[kFoe] == epoch + 1 && break_events(ctx, from) == 1,
          "the successful break removed the existing 843 effect before awarding levels");
    check_levels(ctx, 1);
}

void test_break_boost() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    establish(mother);
    establish(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same-seed direct play reached the awarded levels");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_levels(replay, 1);
    parked.matches(replay, "the clone preserved the awarded stages and the broken target window");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the sibling switched away from the boosted owner");
    check_levels(other, 0);
    parked.matches(root, "the sibling's switch did not clear the source's stages");
    parked.matches(replay, "the sibling's switch did not clear replay's stages");
    const Checkpoint sibling_parked(other);
    const auto both = [&](Action owner, Action foe) {
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        before.matches(direct.context(), "replay did not advance direct play");
        parked.matches(root, "future successful and empty breaks did not advance the source");
        sibling_parked.matches(other, "the unboosted sibling stayed separate");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe);
        Checkpoint(direct.context()).matches(replay, "same inputs agree on HP, PP, stages, buckets, RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    auto from = replay.tape_.samples().size();
    both(Action::SelectSkill, Action::Skip);
    check_levels(replay, 1);
    CHECK_EQ(break_events(replay, from), 0, "the same real attack with no round window grants no stages");
    both(Action::Skip, Action::SelectSkill);
    CHECK(live_window(replay), "the actual target reopened its round window after the empty break");
    from = replay.tape_.samples().size();
    both(Action::SelectSkill, Action::Skip);
    CHECK(!live_window(replay) && break_events(replay, from) == 1, "the replay broke exactly the newly applied window");
    check_levels(replay, 2);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_break_boost();
}
