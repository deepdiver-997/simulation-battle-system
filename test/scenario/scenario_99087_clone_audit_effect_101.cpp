// Effect 101: real 12137 [101:30] heals after the attack using the
// final red damage, not the raw amount. Real 15648 gives one red ward.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 12137;
constexpr int kBasic = 10037;
constexpr int kWard = 15648;
constexpr int kMax = 2500;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 135, kMax);
    owner.hp() -= 1;
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kWard, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Attack {
    int own_hp;
    int foe_hp;
    int pp;
    std::size_t from;
    Attack(const BattleContext& ctx, int target)
        : own_hp(pet(ctx, kOwner).hp()), foe_hp(ctx.seerRobot[kFoe].elfPets[target].hp()),
          pp(pet(ctx, kOwner).skills[0].pp), from(ctx.tape_.samples().size()) {}
};

int check_attack(const BattleContext& ctx, const Attack& before, bool blocked) {
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, before.pp - 1, "real 12137 spent its normal PP");
    const int red = before.foe_hp - pet(ctx, kFoe).hp();
    CHECK(blocked ? red == 0 : red > 0, "the real ward prevents HP loss but an unwarded attack lands");
    CHECK_EQ(ctx.resolvedDamage.final, red, "the only hit agrees with the actual final red snapshot");
    CHECK(ctx.ws.guard_detect_damage[kFoe] > 0, "a true red hit reached the pipeline even when finally blocked");
    const int expected = std::min(kMax - before.own_hp, red * 30 / 100);
    CHECK_EQ(pet(ctx, kOwner).hp(), before.own_hp + expected, "healing matches the actual final red amount and missing-HP cap");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], expected, "the round ledger records actual restoration");
    bool damage = false;
    int heals = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe) {
                CHECK(e.amount == red && e.damage_kind == static_cast<int>(DamageKind::NORMAL), "the attack itself is pure red damage");
                damage = true;
            }
            if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) {
                CHECK(damage && e.amount == expected, "the exact heal occurred after real settled red damage");
                ++heals;
            }
        }
    }
    CHECK_EQ(heals, expected > 0 ? 1 : 0, "blocked attacks and full HP do not produce a restoration event");
    return expected;
}

void cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 101, {30});
    check_native(pet(ctx, kFoe).skills[1], 570, {1});
    CHECK(move.id == kMove && move.accuracy == 100 && !move.must_hit &&
              move.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_AFTER_ACTION,
          "use the full real DB attack with the existing after-action route");
    const Attack before(ctx, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    const int healed = check_attack(ctx, before, false);
    CHECK_EQ(healed, 1, "the original actual heal is clamped to one missing point");
    CHECK(ctx.resolvedDamage.final * 30 / 100 > 1, "nominal restoration exceeds the actual missing point");
}

void test_final_damage_heal() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother);
    cast(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same clamped heal");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], 1, "101 clone materialized the true nonzero final-damage heal ledger in ws");
    parked.matches(replay, "the real settled damage and exact clamped HP survived cloning");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Attack sibling_before(other, 1);
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    const int full_heal = check_attack(other, sibling_before, false);
    CHECK(other.on_stage[kFoe] == 1 && full_heal == 0, "the alternate target took real damage while full-HP owner gained nothing");
    parked.matches(root, "the alternate hit did not alter the source HP or PP");
    parked.matches(replay, "the alternate hit did not alter the other fork");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe, int slot = 0) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe, slot);
        fresh_decision(replay);
        control.matches(direct.context(), "the replay did not advance direct play");
        parked.matches(root, "the source kept the actual single-point heal ledger");
        switched.matches(other, "the alternate target stayed separate");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe, slot);
        Checkpoint(direct.context()).matches(replay, "direct play matches actual red and heal, RNG, PP, statuses and buckets");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(Action::Skip, Action::SelectSkill);
    CHECK(pet(replay, kOwner).hp() < kMax, "a genuine opposing attack opened a new heal gap");
    const Attack injured(replay, 0);
    both(Action::SelectSkill, Action::Skip);
    const int healed = check_attack(replay, injured, false);
    CHECK(healed > 1, "a real unblocked hit restored the full non-clamped measured fraction");
    both(Action::Skip, Action::SelectSkill, 1);
    CHECK(std::ranges::any_of(replay.rule_center_.entries(), [](const RuleTicket& t) {
        return t.source_effect_id == 570 && t.remaining_counts == 1;
    }), "the actual 15648 generated an unconsumed red ward");
    const Attack guarded(replay, 0);
    both(Action::SelectSkill, Action::Skip);
    const int warded_heal = check_attack(replay, guarded, true);
    CHECK(guarded.own_hp < kMax && warded_heal == 0, "final red was zero despite a real injury and positive nominal attack damage");
    const Attack after(replay, 0);
    both(Action::SelectSkill, Action::Skip);
    const int after_heal = check_attack(replay, after, false);
    CHECK(after_heal > 0, "actual red damage and healing resume after the ward is spent");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_final_damage_heal();
}
