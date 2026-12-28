// Effect 85: real 18344 [85] transfers the foe's actual positive
// Attack and Speed stages to its user; an empty target adds nothing.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 18344;
constexpr int kBasic = 10037;
constexpr int kBoost = 20010;
constexpr int kAgility = 20017;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBoost, kAgility, kBasic, kBasic, kBasic}, 100, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void stages(const BattleContext& ctx, int attack, int speed) {
    CHECK(ctx.ability_levels[kOwner][kAttack] == attack && ctx.ability_levels[kOwner][kSpeed] == speed,
          "85 clone materialized the authoritative transferred Attack and Speed stages");
    CHECK(ctx.ability_levels[kFoe][kAttack] == 0 && ctx.ability_levels[kFoe][kSpeed] == 0,
          "the opponent does not keep the transferred stages");
}

void prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 85, {});
    check_native(pet(ctx, kFoe).skills[0], 4, {kAttack, 100, 2});
    check_native(pet(ctx, kFoe).skills[1], 4, {kSpeed, 100, 2});
    CHECK(move.id == kMove && move.accuracy == 100 && !move.must_hit && move.priority == 3,
          "the actual one-clause DB carrier keeps its original accuracy and priority");
    for (int slot : {0, 1}) {
        submit(source, kOwner, Action::Skip);
        submit(source, kFoe, Action::SelectSkill, slot);
        fresh_decision(ctx);
    }
    CHECK(ctx.ability_levels[kFoe][kAttack] == 2 && ctx.ability_levels[kFoe][kSpeed] == 2,
          "two genuine skills established the transfer inputs");
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).hp() < hp, "real attack hit and spent PP");
    stages(ctx, 2, 2);
}

void test_transfer() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the true post-transfer decision matches direct play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    stages(replay, 2, 2);
    parked.matches(replay, "the clone retained both true transferred stages");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the alternate fork chose its reserve");
    stages(other, 0, 0);
    parked.matches(root, "a switch in the sibling did not reset the source's stages");
    parked.matches(replay, "a switch in the sibling did not reset the replay's stages");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        control.matches(direct.context(), "the fork did not modify direct play");
        parked.matches(root, "the original transferred stages remained parked");
        switched.matches(other, "the alternate owner stayed separate");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe);
        Checkpoint(direct.context()).matches(replay, "real follow-up damage, PP, stages, timers, RNG and buckets agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(Action::SelectSkill, Action::Skip);
    stages(replay, 2, 2);
    both(Action::Skip, Action::SelectSkill);
    CHECK_EQ(replay.ability_levels[kFoe][kAttack], 2, "the opposing real buff supplied one new positive stage slot");
    both(Action::SelectSkill, Action::Skip);
    stages(replay, 4, 2);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_transfer();
}
