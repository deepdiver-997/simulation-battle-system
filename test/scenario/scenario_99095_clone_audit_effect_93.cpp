// Effect 93: real 19781 [93:100,250] provides a known fixed segment;
// real 15416 [93:50,100] checks that the copied RNG still gates it.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kCertain = 19781;
constexpr int kChance = 15416;
constexpr int kBasic = 10037;
constexpr int kHp = 4000;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kCertain, kChance, kBasic, kBasic, kBasic}, 200, 100, kHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Probe {
    int foe_hp;
    int pp;
    std::size_t from;
    Probe(const BattleContext& ctx, int target, int move_slot)
        : foe_hp(ctx.seerRobot[kFoe].elfPets[target].hp()), pp(pet(ctx, kOwner).skills[move_slot].pp), from(ctx.tape_.samples().size()) {}
};

struct Damage { int red = 0; int fixed = 0; };
Damage check_hit(const BattleContext& ctx, const Probe& probe, int move_slot, int expected_fixed) {
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[move_slot].pp, probe.pp - 1, "the authentic move paid PP");
    Damage d;
    for (std::size_t i = probe.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) d.red += e.amount;
            else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::FIXED) && e.amount == expected_fixed && d.fixed == 0 && d.red == 0,
                      "the actual fixed chance segment precedes red and is not percent-value damage");
                d.fixed = e.amount;
            }
        }
    }
    CHECK_EQ(pet(ctx, kFoe).hp(), probe.foe_hp - d.red - d.fixed, "true HP loss is exactly red plus the rolled fixed segment");
    return d;
}

void prepare(Source& source) {
    auto& ctx = source.context();
    const auto& certain = pet(ctx, kOwner).skills[0];
    const auto& random = pet(ctx, kOwner).skills[1];
    check_native(certain, 93, {100, 250});
    check_native(random, 93, {50, 100});
    CHECK(certain.id == kCertain && certain.must_hit && random.id == kChance && !random.must_hit && random.accuracy == 95,
          "both complete DB carriers retain genuine accuracy and chance");
    CHECK(ctx.grant_immunity(kFoe, ImmunityType::DAMAGE, coverage_all(), 0, 0, 0, false, EffectScope::ON_STAGE, 1) > 0,
          "one actual red-only ward separates the original fixed landed record from red damage");
    const Probe before(ctx, 0, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    const Damage d = check_hit(ctx, before, 0, 250);
    CHECK(d.red == 0 && d.fixed == 250, "the authentic guaranteed fixed clause survives a real red immunity");
}

bool test_rng(unsigned seed) {
    Source mother(fixture(), seed);
    Source direct(fixture(), seed);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the first actual fixed landed hit agrees with direct play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto& hit = replay.last_landed_hit[kFoe][0];
    CHECK(hit.valid && hit.actor == kOwner && hit.kind == static_cast<int>(DamageKind::FIXED) && hit.amount == 250,
          "93 clone materialized the actual fixed last landed hit");
    parked.matches(replay, "the original fixed record and RNG are intact");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Probe switched_before(other, 1, 0);
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    const auto switched = check_hit(other, switched_before, 0, 250);
    CHECK(other.on_stage[kFoe] == 1 && switched.red > 0 && switched.fixed == 250,
          "the genuine switched target took both the guaranteed fixed segment and ordinary red");
    parked.matches(root, "an alternate target did not alter the mother");
    parked.matches(replay, "an alternate target did not alter the replay's landed record");
    const Checkpoint sibling_parked(other);
    bool proc = false, no_proc = false;
    for (int i = 0; i < 3; ++i) {
        const Probe before(replay, 0, 1);
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, 1);
        submit(*fork, kFoe, Action::Skip);
        const Damage d = check_hit(replay, before, 1, 100);
        if (d.red > 0) {
            proc = proc || d.fixed == 100;
            no_proc = no_proc || d.fixed == 0;
        }
        control.matches(direct.context(), "the replay did not advance unrelated RNG or PP");
        parked.matches(root, "later chance rolls did not overwrite the original fixed record");
        sibling_parked.matches(other, "the guaranteed fixed hit on the other target is separate");
        submit(direct, kOwner, Action::SelectSkill, 1);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "real hit and chance outcomes, exact HP, PP, timers, RNG and buckets agree");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "chance draw counts agree too");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
    return proc && no_proc;
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    for (unsigned seed : {1234u, 42u, 9u, 21u, 61u, 100u, 456u, 9021u}) {
        if (test_rng(seed)) return 0;
    }
    CHECK(false, "the deterministic 50% carriers must land at least one actual fixed and one red-only hit after cloning");
}
