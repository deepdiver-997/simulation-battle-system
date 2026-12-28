// Effect 88: real 15936 [88:50,2] doubles the current power view only
// when its native roll succeeds. The original DB power must not change.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 15936;
constexpr int kBasic = 10037;
constexpr int kBase = 110;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 120, 4000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 4000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_boost(const BattleContext& ctx) {
    CHECK_EQ(ctx.ws.skill_power_view[kOwner].value, 2 * kBase, "88 clone materialized the actual rolled doubled power in ws");
    CHECK_EQ(pet(ctx, kOwner).skills[0].power, kBase, "temporary power never overwrote the actual DB definition");
}

struct Probe {
    int hp;
    int pp;
    explicit Probe(const BattleContext& ctx) : hp(pet(ctx, kFoe).hp()), pp(pet(ctx, kOwner).skills[0].pp) {}
};

int check_result(const BattleContext& ctx, const Probe& before) {
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, before.pp - 1, "the actual attempted carrier consumed one PP");
    CHECK_EQ(pet(ctx, kOwner).skills[0].power, kBase, "the cloned skill's actual power stays immutable");
    const int amount = before.hp - pet(ctx, kFoe).hp();
    if (amount == 0) return 0;
    CHECK_EQ(ctx.resolvedDamage.final, amount, "the actual red loss matches the settled damage");
    const int power = ctx.ws.skill_power_view[kOwner].value;
    CHECK(power == kBase || power == 2 * kBase, "real hit used either the base or exact doubled power");
    return power;
}

int cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 88, {50, 2});
    CHECK(move.id == kMove && move.power == kBase && move.accuracy == 95 && !move.must_hit,
          "the real DB move carries unchanged accuracy and chance arguments");
    const Probe before(ctx);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    return check_result(ctx, before);
}

bool test_rolls(unsigned seed) {
    Source mother(fixture(), seed);
    if (cast(mother) != 2 * kBase) return false;
    Source direct(fixture(), seed);
    const int direct_power = cast(direct);
    CHECK_EQ(direct_power, 2 * kBase, "same-seed direct play produces the same actual doubled power");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the genuine roll and post-hit decision agree with straight play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_boost(replay);
    parked.matches(replay, "the branch retained the previous rolled hit as well as the RNG cursor");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && pet(other, kFoe).hp() < 4000 && other.ws.skill_power_view[kOwner].value == 60,
          "the genuine ordinary attack follows its own base power against the replacement enemy");
    parked.matches(root, "using the sibling did not overwrite the source's rolled double power");
    parked.matches(replay, "using the sibling did not advance the other fork's RNG");
    const Checkpoint switched(other);

    bool normal = false;
    for (int i = 0; i < 3; ++i) {
        const Probe before(replay);
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill);
        submit(*fork, kFoe, Action::Skip);
        const int power = check_result(replay, before);
        normal = normal || power == kBase;
        control.matches(direct.context(), "branch rolling does not advance the independent control");
        parked.matches(root, "the original double power and RNG stayed parked");
        switched.matches(other, "the alternative target and its ordinary attack stayed separate");
        submit(direct, kOwner, Action::SelectSkill);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "same-seed real damage, PP, RNG, stages, statuses and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "draw counts match exactly");
    }
    return normal;
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    for (unsigned seed : {1234u, 42u, 9u, 21u, 61u, 100u, 456u, 9021u}) {
        if (test_rolls(seed)) return 0;
    }
    CHECK(false, "the deterministic real inputs must show both a boosted and later non-boosted landed attack");
}
