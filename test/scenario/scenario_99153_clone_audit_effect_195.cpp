// Effect 195: whole 13178 [195] ignores positive special Defense for
// its real hit, but preserves negative Defense and never clears the stage.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 13178, kPlain = 10013, kBoost = 20064, kDrop = 20053;
constexpr int kDefense = static_cast<int>(NumericalPropertyIndex::SPECIAL_DEFENSE);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kPlain, kDrop, kPlain, kPlain}, 200, 100, 4200);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBoost, kPlain, kPlain, kPlain, kPlain}, 100, 100, 4200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int hit(auto& battle, int slot, int stage) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[slot];
    const int hp = pet(ctx, kFoe).hp(), pp = move.pp;
    submit(battle, kOwner, Action::SelectSkill, slot);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(red > 0 && pet(ctx, kFoe).hp() == hp - red && move.pp == pp - 1,
          "the original special attack paid real PP and exactly reconciles actual red damage");
    CHECK_EQ(ctx.ability_levels[kFoe][kDefense], stage, "the actual authoritative special Defense stage was never removed by the hit");
    CHECK(!ctx.ws.boost_pierced[kFoe], "no one-hit piercing flag leaks into the next decision");
    return red;
}

void lower(auto& battle, int expected) {
    const auto& ctx = battle.context();
    submit(battle, kOwner, Action::SelectSkill, 2);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kDefense], expected, "the true DB stage-drop move changes the raw special Defense slot");
}

int prepare(Source& battle, int stage) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 195, {});
    check_native(pet(ctx, kOwner).skills[2], 5, {kDefense, 100, -2});
    check_native(pet(ctx, kFoe).skills[0], 4, {kDefense, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 150 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && pet(ctx, kOwner).skills[1].type == SkillType::Special,
          "the authentic 13178 and plain special attack retain original properties");
    if (stage < 0) lower(battle, stage);
    else {
        submit(battle, kOwner, Action::Skip);
        submit(battle, kFoe, stage == 0 ? Action::Skip : Action::SelectSkill);
        fresh_decision(ctx);
    }
    CHECK_EQ(ctx.ability_levels[kFoe][kDefense], stage, "the intended genuine negative, neutral or positive raw stage is present");
    return hit(battle, 0, stage);
}

void test_pierce() {
    Source neutral(fixture(), 1234u);
    Source lowered(fixture(), 1234u);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int base = prepare(neutral, 0), weak = prepare(lowered, -2);
    const int pierced = prepare(mother, 2), straight = prepare(direct, 2);
    CHECK(pierced == base && straight == pierced && weak > base,
          "real damage ignores positive special Defense, yet benefits from actual negative special Defense");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the complete original special piercing result is reproducible");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto& record = replay.last_landed_hit[kFoe][replay.on_stage[kFoe]];
    CHECK(record.valid && record.actor == kOwner && record.amount == pierced && record.kind == static_cast<int>(DamageKind::NORMAL),
          "195 clone materialized the genuine special piercing red hit record");
    parked.matches(replay, "the branch retained actual piercing red and preserved the still-boosted target");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    lower(*sibling, 0);
    lower(*sibling, -2);
    hit(*sibling, 0, -2);
    parked.matches(root, "the alternate debuffs and original attack did not change the parked positive stage");
    parked.matches(replay, "the alternate stage path did not advance replay");
    const Checkpoint switched(other);

    for (int slot : {1, 0, 1}) {
        const Checkpoint control(direct.context());
        const int actual = hit(*fork, slot, 2);
        control.matches(direct.context(), "replay did not advance its independent direct control");
        parked.matches(root, "the original red ledger and positive stage stay parked");
        switched.matches(other, "the alternate negative stage result remained separate");
        const int ordinary = hit(neutral, slot, 0);
        const int same = hit(direct, slot, 2);
        CHECK(actual == same && (slot == 0 ? actual == ordinary : actual < ordinary),
              "only the real 195 carrier pierces Defense; the plain same-seed special hit is reduced");
        Checkpoint(direct.context()).matches(replay, "real red damage, PP, stages, buckets, RNG and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_pierce();
}
