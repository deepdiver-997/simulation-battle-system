// Effect 925: full 36238 [925:100]. Use actual damage and healing
// to compare full HP with one missing point before the native HIT.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMaxHp = 4000;
constexpr int kMove = 36238, kHeal = 20309, kWeak = 10004, kBasic = 10037, kBasePower = 150;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kHeal, kBasic, kBasic, kBasic}, 200, 100, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kWeak, kBasic, kBasic, kBasic, kBasic}, 100, 1, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kWeak, kBasic, kBasic, kBasic, kBasic}, 90, 1, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int weak_hit(auto& fight) {
    const auto& ctx = fight.context();
    const auto hp = pet(ctx, kOwner).hp(), pp = pet(ctx, kFoe).skills[0].pp;
    submit(fight, kOwner, Action::Skip);
    submit(fight, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    const int damage = hp - pet(ctx, kOwner).hp();
    CHECK(damage > 0 && pet(ctx, kFoe).skills[0].pp == pp - 1 && ctx.resolvedDamage.attackerId == kFoe &&
              ctx.resolvedDamage.final == damage, "the original weak attack actually created the measured missing HP");
    return damage;
}

void heal(auto& fight, bool refill) {
    const auto& ctx = fight.context();
    const int hp = pet(ctx, kOwner).hp(), pp = pet(ctx, kOwner).skills[1].pp;
    submit(fight, kOwner, refill ? Action::SelectSkill : Action::Skip, refill ? 1 : 0);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(hp < kMaxHp && pet(ctx, kOwner).hp() == (refill ? kMaxHp : hp) &&
              pet(ctx, kOwner).skills[1].pp == pp - int(refill),
          "the exact genuine missing HP can be filled by the original 43, or kept with a legal skip");
}

void prepare(Source& fight, bool refill) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == kBasePower && move.accuracy == 95 &&
              move.must_hit && move.priority == 0 && move.carryEffects.empty(), "the complete real 36238 uses its original hit rules");
    check_native(move, 925, {100});
    check_native(pet(ctx, kOwner).skills[1], 43, {3});
    const int loss = weak_hit(fight);
    CHECK_EQ(loss, 1, "the authentic weak attack creates exactly one missing HP, without setting current HP directly");
    heal(fight, refill);
}

int attack(auto& fight, bool full, bool switch_target = false) {
    const auto& ctx = fight.context();
    const int slot = switch_target ? 1 : ctx.on_stage[kFoe];
    const int hp = ctx.seerRobot[kFoe].elfPets[slot].hp(), pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    CHECK_EQ(pet(ctx, kOwner).hp() == kMaxHp, full, "actual HP establishes this cast's strict full-health gate");
    submit(fight, kOwner, Action::SelectSkill);
    submit(fight, kFoe, switch_target ? Action::ChoosePet : Action::Skip, switch_target ? 1 : 0);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == slot && pet(ctx, kOwner).skills[0].pp == pp - 1 &&
              pet(ctx, kOwner).skills[0].power == kBasePower && ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT,
          "the full original skill really hit, retaining its actual DB power and PP rules");
    const int expected = full ? 2 * kBasePower : kBasePower;
    CHECK_EQ(ctx.ws.skill_power_view[kOwner].value, expected, "exact real power view applies only at full HP");
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(red > 0 && hp - pet(ctx, kFoe).hp() == red, "actual HP loss came from the real effective power calculation");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.amount == red &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL);
    }), 1, "actual red result is confirmed on the real battle tape");
    return red;
}

void test_gate() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), injured(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    prepare(injured, false);
    CHECK(mother.context().rng().state() == injured.context().rng().state(), "the real one-point heal and skip leave equal natural RNG cursors");
    const int boosted = attack(mother, true), straight = attack(direct, true), ordinary = attack(injured, false);
    CHECK(boosted == straight && boosted > ordinary && pet(injured.context(), kOwner).hp() == kMaxHp - 1,
          "the same-seed more powerful real hit comes from full HP, not one missing point");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "identical genuine full-HP use reaches the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.skill_power_view[kOwner].value, 2 * kBasePower, "925 clone materialized the actual doubled full-HP power view");
    CHECK_EQ(replay.ws.raw_attack_damage[kOwner], boosted, "actual red result was materialized beside its power input");
    parked.matches(replay, "real power, HP and PP are retained exactly");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int old_hp = pet(other, kFoe).hp();
    attack(*sibling, true, true);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == old_hp,
          "alternate real hit is directed at the reserve only");
    parked.matches(root, "the alternate target did not affect the original result");
    parked.matches(replay, "the alternate target did not advance the replay");
    const Checkpoint switched(other);
    const auto paired = [&](auto apply) {
        const Checkpoint previous(direct.context());
        apply(*fork);
        previous.matches(direct.context(), "the replay cannot advance independent straight play");
        parked.matches(root, "later real actions did not change the original cloned power");
        switched.matches(other, "later real actions did not change the alternate target");
        apply(direct);
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, stages, timing buckets, RNG and tape agree after continuation");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly timers agree");
    };
    paired([](auto& f) { weak_hit(f); });
    paired([](auto& f) { attack(f, false); });
    paired([](auto& f) { heal(f, true); });
    paired([](auto& f) { attack(f, true); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_gate();
}
