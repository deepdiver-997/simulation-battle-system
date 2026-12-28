// Effect 494: complete 14325 [494] ignores the target's real +2 Defense
// for its own hit only. A plain follow-up sees the authoritative stage again.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
// 20052 supplies +2 to raw slot 2, which the current physical damage formula reads as Defense.
constexpr int kMove = 14325, kDefenseMove = 20052, kBasic = 10037;
constexpr int kDefense = static_cast<int>(NumericalPropertyIndex::DEFENSE), kHp = 4000;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kDefenseMove, kBasic, kBasic, kBasic, kBasic}, 100, 100, kHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kDefenseMove, kBasic, kBasic, kBasic, kBasic}, 80, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_record(const BattleContext& ctx, int red) {
    const auto& hit = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
    CHECK(hit.valid && hit.actor == kOwner && hit.amount == red && hit.kind == static_cast<int>(DamageKind::NORMAL),
          "494 clone materialized the real Defense-piercing landed red record");
}

int attack(auto& battle, int slot, int defense) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[slot];
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    submit(battle, kOwner, Action::SelectSkill, slot);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(red > 0 && pet(ctx, kFoe).hp() == hp - red && move.pp == pp - 1,
          "the unmodified DB move landed its actual red damage and paid finite PP");
    CHECK_EQ(ctx.ability_levels[kFoe][kDefense], defense, "a piercing hit does not remove the authoritative positive Defense stage");
    CHECK(!ctx.ws.boost_pierced[kFoe], "the short hit-only flag did not remain active at the decision");
    check_record(ctx, red);
    return red;
}

int prepare(Source& battle, bool boosted) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 494, {});
    check_native(pet(ctx, kFoe).skills[0], 4, {kDefense, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 70 && move.priority == 2 &&
              move.accuracy == 100 && !move.must_hit, "the original 14325 is the complete real DB attack");
    submit(battle, kOwner, Action::Skip);
    submit(battle, kFoe, boosted ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kDefense], boosted ? 2 : 0, "only the authentic 20052 raises the target slot read as physical Defense");
    return attack(battle, 0, boosted ? 2 : 0);
}

void test_pierce() {
    Source control(fixture(), 1234u);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int clean = prepare(control, false);
    const int pierced = prepare(mother, true);
    const int paired = prepare(direct, true);
    CHECK(clean > 0 && pierced == clean && paired == pierced,
          "actual damage with a +2 target equals the same-seed neutral-Defense hit only for this real move");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both boosted-target duels reached the same true piercing damage");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_record(replay, pierced);
    parked.matches(replay, "the clone materialized the actual hit but not a lingering piercing flag");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kFoe], 1, "only the alternate target switched in");
    attack(*sibling, 1, 0);
    CHECK_EQ(other.seerRobot[kFoe].elfPets[0].hp(), pet(root, kFoe).hp(), "the genuine alternate hit only damaged its active target");
    parked.matches(root, "the alternate target did not mutate the source's hit or stat stage");
    parked.matches(replay, "the alternate target did not advance replay");
    const Checkpoint switched(other);

    for (int slot : {1, 0, 1}) {
        const Checkpoint before(direct.context());
        const int actual = attack(*fork, slot, 2);
        before.matches(direct.context(), "the fork did not advance independent direct play");
        parked.matches(root, "true subsequent attacks did not alter the parked piercing hit");
        switched.matches(other, "the genuine switch branch stayed independent");
        const int ordinary = attack(control, slot, 0);
        const int direct_red = attack(direct, slot, 2);
        CHECK_EQ(actual, direct_red, "the same boosted target receives identical true red damage in both duels");
        CHECK(slot == 1 ? actual < ordinary : actual == ordinary,
              "the original piercing move ignores Defense, but the ordinary same-seed hit does not");
        Checkpoint(direct.context()).matches(replay, "real HP, PP, stage, buckets, RNG and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_pierce();
}
