// Effect 1130: full 27653 [1130:1] doubles the real all-slot drop at a
// one-HP disadvantage; the original recovery move restores a true tie.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 27653, kHeal = 20309, kBasic = 10037;
constexpr int kHp = 3500;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kHeal, kBasic, kBasic, kBasic}, 200, 100, kHp);
    owner.hp() -= 1;
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_stages(const BattleContext& ctx, int expected) {
    for (int slot = 0; slot < BattleContext::kAbilityLevelSlotCount; ++slot) {
        CHECK_EQ(ctx.ability_levels[kFoe][slot], expected, "1130 clone materialized the exact actual all-slot drops including Accuracy");
        CHECK_EQ(ctx.ability_levels[kOwner][slot], 0, "the owner is not itself weakened");
    }
}

void prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1130, {1});
    check_native(pet(ctx, kOwner).skills[1], 43, {3});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 95 && !move.must_hit,
          "the full original 27653 carrier retains its real accuracy and attributes");
    CHECK(pet(ctx, kOwner).hp() == kHp - 1 && pet(ctx, kFoe).hp() == kHp,
          "the actual absolute HP difference is only one point");
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the genuine carrier spent PP");
    check_stages(ctx, -2);
}

void test_weakening() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the two games reproduced the true doubled stage drops");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_stages(replay, -2);
    parked.matches(replay, "a new branch retains the actual accumulated stages");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kFoe], 1, "only the sibling switched to a new target");
    check_stages(other, 0);
    parked.matches(root, "the alternate change of target did not clear the source's drops");
    parked.matches(replay, "the alternate target did not clear replay's drops");
    const Checkpoint switched(other);

    int stage = -2;
    for (int slot : {1, 0, 0}) {
        const int pp = pet(replay, kOwner).skills[slot].pp;
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, slot);
        submit(*fork, kFoe, Action::Skip);
        fresh_decision(replay);
        control.matches(direct.context(), "the replay does not advance its independent control");
        parked.matches(root, "the parked disadvantage and original drops did not change");
        switched.matches(other, "the switched target stayed independently unweakened");
        CHECK(pet(replay, kOwner).hp() == kHp && pet(replay, kFoe).hp() == kHp &&
                  pet(replay, kOwner).skills[slot].pp == pp - 1,
              "a real recovery closes the one-HP gap and subsequent attribute actions keep the actual tie");
        if (slot == 1) CHECK_EQ(replay.ws.last_heal_amount[kOwner], 1, "genuine recovery clamps to the missing point");
        else --stage;
        check_stages(replay, stage);
        submit(direct, kOwner, Action::SelectSkill, slot);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "actual all-slot stages, HP, PP, buckets, RNG and tape match direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_weakening();
}
