// Effect 198: real 16475 [198:1,1] chooses one actual stage to drop.
// The branch keeps the specific nonzero slot and RNG for later selections.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 16475;
constexpr int kBasic = 10037;
using Stages = std::array<int, BattleContext::kAbilityLevelSlotCount>;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Stages levels(const BattleContext& ctx) {
    Stages result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = ctx.ability_levels[kFoe][i];
    return result;
}

struct Probe {
    Stages before;
    int hp;
    int pp;
    std::size_t from;
    Probe(const BattleContext& ctx, int target, Stages levels_before)
        : before(levels_before), hp(ctx.seerRobot[kFoe].elfPets[target].hp()),
          pp(pet(ctx, kOwner).skills[0].pp), from(ctx.tape_.samples().size()) {}
};

void check_drop(const BattleContext& ctx, const Probe& probe) {
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < probe.hp && pet(ctx, kOwner).skills[0].pp == probe.pp - 1,
          "the original successful red hit spent PP");
    const auto after = levels(ctx);
    int selected = -1;
    for (std::size_t i = 0; i < after.size(); ++i) {
        if (after[i] == probe.before[i]) continue;
        CHECK(selected < 0 && after[i] == probe.before[i] - 1, "one and only one true slot decreased by one stage");
        selected = static_cast<int>(i);
    }
    CHECK(selected >= 0, "the selected random slot contains an actual nondefault stage");
    CHECK_EQ(count_events(ctx, probe.from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == selected &&
               e.level_delta == -1 && e.level_after == after[selected];
    }), 1, "one real stat event names the exact authoritative slot and value");
}

void cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 198, {1, 1});
    CHECK(move.id == kMove && move.must_hit && move.accuracy == 95 && move.power == 150,
          "the real carrier retains its actual hit behavior and parameters");
    const Probe probe(ctx, 0, Stages{});
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_drop(ctx, probe);
}

void test_drop() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother);
    cast(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same authentic random stage drop");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(levels(replay) == levels(root), "198 clone materialized the exact nonzero random drop in ability_levels");
    parked.matches(replay, "the clone retained both selected stage and RNG cursor");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Probe switched_before(other, 1, Stages{});
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    check_drop(other, switched_before);
    CHECK_EQ(other.on_stage[kFoe], 1, "the alternate hit dropped a stage on the genuine new target");
    parked.matches(root, "switching and applying a new random drop did not change the source");
    parked.matches(replay, "a separate fork did not consume the replay RNG");
    const Checkpoint switched(other);

    for (int round = 0; round < 3; ++round) {
        const Probe before(replay, 0, levels(replay));
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill);
        submit(*fork, kFoe, Action::Skip);
        check_drop(replay, before);
        control.matches(direct.context(), "the fork did not advance the control");
        parked.matches(root, "later random draws did not mutate the original stage");
        switched.matches(other, "the alternate target and its rolled slot stayed independent");
        submit(direct, kOwner, Action::SelectSkill);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "same seeded real attacks match the exact stat slot, HP, PP, RNG, buckets and events");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "draw counts agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_drop();
}
