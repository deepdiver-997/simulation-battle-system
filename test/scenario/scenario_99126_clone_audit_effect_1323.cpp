// Effect 1323: full 32173 [1323:80] heals from real final red damage.
// The real 17081 crit window enables pink damage equal to actual restored HP.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 32173, kWindow = 17081, kBasic = 10037;
constexpr int kMax = 3500;

std::array<SeerRobot, 2> fixture(int missing) {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kWindow, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() -= missing;
    auto reserve = scenario::make_pet(2, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 180, 100, kMax);
    reserve.hp() -= 900;
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int attack(auto& battle, bool crit) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const int pp = move.pp;
    const int hp = pet(ctx, kOwner).hp();
    const int foe_hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    int red = 0, pink = 0, healed = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.actor == kOwner && e.target == kFoe && e.type == EventType::EVENT_TAKE_DAMAGE) {
                if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
                else {
                    CHECK(e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE), "the critical follow-up is equal-value pink damage");
                    pink += e.amount;
                }
            }
            if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) healed += e.amount;
        }
    }
    CHECK(red > 0 && move.pp == pp - 1 && red == ctx.ws.raw_attack_damage[kOwner],
          "the true 1323 carrier landed and spent PP, with the actual red amount in its damage ledger");
    CHECK_EQ(ctx.resolvedDamage.isCrit, crit, "the intact real crit window changes the genuine hit, without altering the move's crit rate");
    const int expected = std::min(kMax - hp, red * 80 / 100);
    CHECK(healed == expected && pet(ctx, kOwner).hp() == hp + expected && ctx.ws.last_heal_amount[kOwner] == expected,
          "restoration is 80% of final red damage, capped at missing HP");
    CHECK(pink == (crit ? expected : 0) && pet(ctx, kFoe).hp() == foe_hp - red - pink,
          "real critical pink equals actual restoration, and normal hits deal no pink");
    return expected;
}

void arm(Source& battle) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& win = pet(ctx, kOwner).skills[1];
    check_native(move, 1323, {80});
    check_native(win, 582, {2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 95 &&
              !move.must_hit && move.critical_strike_rate == 0.0f && win.id == kWindow,
          "both original DB attacks are unmodified, including critical rates and hit rules");
    const int hp = pet(ctx, kFoe).hp();
    const int pp = win.pp;
    submit(battle, kOwner, Action::SelectSkill, 1);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && pet(ctx, kFoe).hp() > 0 && win.pp == pp - 1,
          "real nonlethal 17081 qualifies for the two-round critical window");
}

void test_heal() {
    Source capped(fixture(1), 1235u);
    arm(capped);
    const int one = attack(capped, true);
    CHECK_EQ(one, 1, "critical pink is one when only one point of real healing is possible");
    Source mother(fixture(2400), 1235u);
    Source direct(fixture(2400), 1235u);
    arm(mother);
    arm(direct);
    const int healed = attack(mother, true);
    const int direct_healed = attack(direct, true);
    CHECK(healed > 1 && healed == direct_healed, "both independent duels reach the actual nontrivial critical restoration");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same-seed play reached the whole real heal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], healed, "1323 clone materialized the exact actual critical restoration in ws");
    parked.matches(replay, "the clone retained real red, pink, restoration and remaining crit window");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the alternate branch changed the active healer");
    const int alternate = attack(*sibling, false);
    CHECK(alternate > 0 && other.seerRobot[kOwner].elfPets[0].hp() == pet(root, kOwner).hp(),
          "the switched healer does not inherit the crit window and cannot heal the benched pet");
    parked.matches(root, "the alternate healer cannot modify the parked healing ledger");
    parked.matches(replay, "the alternate branch consumed no round of replay's critical window");
    const Checkpoint switched(other);

    for (bool crit : {true, false, false}) {
        const Checkpoint control(direct.context());
        const int fork_healed = attack(*fork, crit);
        control.matches(direct.context(), "replay cannot advance the independent control");
        parked.matches(root, "later healing does not alter the parked critical restoration");
        switched.matches(other, "the switched recipient remained independent");
        const int control_healed = attack(direct, crit);
        CHECK_EQ(fork_healed, control_healed, "the original heal amount matches across played continuations");
        Checkpoint(direct.context()).matches(replay, "real HP, PP, stages, RNG, buckets and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_heal();
}
