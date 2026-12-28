// Effect 2: move 10023 has sole [2], base power 65. Only the target's
// current HP below half rewrites power. The DB heal 20309 crosses the boundary.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 10023;
constexpr int kHeal = 20309;
constexpr int kBasic = 10037;
constexpr int kMax = 1200;
constexpr int kPower = 65;

std::array<SeerRobot, 2> fixture(int target_hp) {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    auto foe = scenario::make_pet(2, "audit fixture", {kHeal, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    foe.hp() = target_hp;
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

int hp(const BattleContext& ctx, int slot = 0) { return ctx.seerRobot[kFoe].elfPets[slot].hp(); }

void check_power(const BattleContext& ctx, int expected) {
    const auto& view = ctx.ws.skill_power_view[kOwner];
    CHECK_EQ(view.value, expected, "2 clone retained the actual low-target-HP power in ws");
    CHECK(!view.rewritten, "recalculation consumed the flag, but retained the resolved power");
}

int attack(const BattleContext& ctx, int slot, int power, auto&& round) {
    const int before = hp(ctx, slot);
    const int pp = ctx.seerRobot[kOwner].elfPets[0].skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    round();
    fresh_decision(ctx);
    CHECK_EQ(ctx.on_stage[kFoe], slot, "the intended target received the attack");
    CHECK_EQ(ctx.seerRobot[kOwner].elfPets[0].skills[0].pp, pp - 1, "the real DB attack spent PP");
    check_power(ctx, power);
    const int amount = before - hp(ctx, slot);
    CHECK(amount > 0 && ctx.ws.raw_attack_damage[kOwner] == amount, "actual red loss matches the unmodified raw ledger");
    CHECK_EQ(count_events(ctx, from, [amount](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount == amount;
    }), 1, "one exact NORMAL damage segment accounted for actual loss");
    return amount;
}

int open(Source& source, int expected) {
    auto& ctx = source.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    check_native(move, 2, {});
    check_native(ctx.getPet(kFoe).skills[0], 43, {3});
    CHECK(move.id == kMove && move.power == kPower && move.accuracy == 100 && !move.must_hit,
          "the actual DB attack keeps its original power and base accuracy");
    return attack(ctx, 0, expected, [&] {
        submit(source, kOwner, Action::SelectSkill);
        submit(source, kFoe, Action::Skip);
    });
}

void test_power() {
    Source equal(fixture(kMax / 2), 1234u);
    const int equal_red = open(equal, kPower);
    Source mother(fixture(kMax / 2 - 1), 1234u);
    Source direct(fixture(kMax / 2 - 1), 1234u);
    const int boosted_red = open(mother, 2 * kPower);
    CHECK(boosted_red > equal_red, "one point below half increased actual damage; equality did not");
    CHECK_EQ(open(direct, 2 * kPower), boosted_red, "independent play reached the same amplified hit");
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "same seed gave the same amplified decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_power(replay, 2 * kPower);
    parked.matches(replay, "the clone retained the original red settlement");

    auto sibling = mother.clone();
    attack(sibling->context(), 1, kPower, [&] {
        submit(*sibling, kFoe, Action::ChoosePet, 1);
        submit(*sibling, kOwner, Action::SelectSkill);
    });
    CHECK_EQ(hp(sibling->context()), hp(ctx), "the original target remained on the bench with its old HP");
    parked.matches(ctx, "a switched target did not change the mother");
    parked.matches(replay, "a switched target did not change the other fork");
    const Checkpoint switched(sibling->context());
    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork did not advance the direct battle");
        parked.matches(ctx, "the source remained at its boosted decision");
        check_power(ctx, 2 * kPower);
        switched.matches(sibling->context(), "the switched branch stayed independent");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "both real FSMs agree after the same input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "actual timers agree");
    };
    CHECK(hp(replay) < kMax / 2, "the first attack left enough headroom for a real threshold-crossing heal");
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill); // Restore one third of max HP.
    fresh_decision(replay);
    CHECK(hp(replay) > kMax / 2 && replay.ws.last_heal_amount[kFoe] == kMax / 3,
          "a real restore crossed the threshold before the attack");
    attack(replay, 0, kPower, [&] {
        both(kOwner, Action::SelectSkill);
        both(kFoe, Action::Skip);
    });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_power();
}
