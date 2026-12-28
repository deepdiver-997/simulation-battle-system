// Effect 567: real 16059 [567] doubles ordinary red damage if the
// foe's innate type counters the owner's innate type. The attack itself
// uses the distinct real Myth element; that is not the predicate.
#include "clone_audit_harness.h"

#include <numerical-calculation/calculation.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 16059;
constexpr int kBasic = 10037;
constexpr int kFire = 3;
constexpr int kWater = 2;
constexpr int kGrass = 1;
constexpr int kMyth = 14;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 150, 3000);
    auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3000);
    auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 3000);
    owner.elementalAttributes[0] = kFire;
    foe.elementalAttributes[0] = kWater;
    reserve.elementalAttributes[0] = kGrass;
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Probe {
    int hp;
    int pp;
    Probe(const BattleContext& ctx, int target)
        : hp(ctx.seerRobot[kFoe].elfPets[target].hp()), pp(pet(ctx, kOwner).skills[0].pp) {}
};

void check_hit(const BattleContext& ctx, const Probe& before, int target) {
    fresh_decision(ctx);
    CHECK_EQ(ctx.on_stage[kFoe], target, "the attack targeted the genuine selected opponent");
    const auto& own = pet(ctx, kOwner).elementalAttributes;
    const auto& foe = pet(ctx, kFoe).elementalAttributes;
    CHECK(own[0] == kFire && foe[0] == (target == 0 ? kWater : kGrass), "the real pets have the specified innate elements");
    CHECK_EQ(Calculation::calculateRestraintMultiples(foe.data(), own.data()) > 1.0, target == 0,
             "the true matchup table makes Water, but not Grass, a predator of Fire");
    CHECK_EQ(ctx.ws.skill_element_view[kOwner][0], kMyth, "the actual skill element is distinct from the innate predicate");
    CHECK_EQ(ctx.ws.damage_add_pct[kOwner], target == 0 ? 100 : 0, "ordinary AMP is doubled only for an actual innate predator");
    const int raw = ctx.ws.guard_detect_damage[kFoe];
    CHECK(raw > 0 && ctx.ws.guard_detect_happened[kFoe], "the real skill damaged its target and produced a pre-AMP red record");
    CHECK_EQ(before.hp - pet(ctx, kFoe).hp(), raw * (target == 0 ? 2 : 1), "authentic HP loss reconciles exact ordinary amplification");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, before.pp - 1, "the original real attack paid PP");
}

void cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 567, {});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 120 && move.accuracy == 100 &&
              !move.must_hit && move.element[0] == kMyth, "the real DB move retains its authentic stats and element");
    const Probe before(ctx, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_hit(ctx, before, 0);
}

void test_predator() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother);
    cast(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same real predator AMP outcome");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.damage_add_pct[kOwner], 100, "567 clone materialized the genuine predator AMP in ws");
    parked.matches(replay, "the branch preserved the actual doubled result and pre-AMP state");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Probe before_switch(other, 1);
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    check_hit(other, before_switch, 1);
    parked.matches(root, "the alternate target did not clear the source's real AMP record");
    parked.matches(replay, "the alternate target did not clear the other fork's record");
    const Checkpoint switched(other);

    for (int target : {0, 1, 1}) {
        const auto action = replay.on_stage[kFoe] == target ? Action::Skip : Action::ChoosePet;
        const Probe before(replay, target);
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill);
        submit(*fork, kFoe, action, target);
        check_hit(replay, before, target);
        control.matches(direct.context(), "the fork is independent of direct play");
        parked.matches(root, "the genuine doubled result stays parked in the source");
        switched.matches(other, "the alternate branch's result stays separate");
        submit(direct, kOwner, Action::SelectSkill);
        submit(direct, kFoe, action, target);
        Checkpoint(direct.context()).matches(replay, "same targets and RNG give the same actual red, HP, PP and buckets");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_predator();
}
