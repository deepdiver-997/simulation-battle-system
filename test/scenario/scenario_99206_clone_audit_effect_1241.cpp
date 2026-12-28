// 1241: full 36815 [1241:250,2]. A real attack establishes each side of the
// strict half-HP threshold; fixed damage and actual healing are tracked apart.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 36815, kBasic = 10037, kBase = 250;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture(int max_hp) {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove, kBasic, kBasic, kBasic, kBasic}, 220, 150, max_hp);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kMove, kBasic, kBasic, kBasic, kBasic}, 210, 150, max_hp);
    const auto foe = scenario::make_pet(3, "audit target", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 1300, 7000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game, kOwner, own, own_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real FSM reached its following decision");
}

int wound(auto& game) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx, kFoe).skills[0];
    const int hp = pet(ctx, kOwner).hp(), pp = skill.pp;
    const auto draws = ctx.rng().draw_count();
    turn(game, Action::Skip, 0, Action::SelectSkill);
    const int lost = hp - pet(ctx, kOwner).hp();
    CHECK(skill.id == kBasic && skill.must_hit && skill.pp == pp - 1 && lost > 0 && pet(ctx, kOwner).hp() > 0 &&
              ctx.rng().draw_count() == draws + 1, "genuine ordinary 10037 damages from real initial stats and original PP");
    return lost;
}

struct Hit { int prior_hp, accuracy, red, fixed, heal; bool operator==(const Hit&) const = default; };

Hit strike(auto& game, int max_hp, bool doubled) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1241, {kBase,2});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 140 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty() &&
              move.effectBranches().size() == 1 && move.critical_strike_rate == 0.0f && Skills(kMove).critical_strike_rate == 0.0f,
          "unchanged complete real 36815 keeps its original natural 95-percent hit and finite PP");
    const int own = pet(ctx, kOwner).hp(), foe = pet(ctx, kFoe).hp(), pp = move.pp;
    CHECK((2 * own < max_hp) == doubled, "the real same-turn pre-hit HP is on the expected side of strict half");
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next() % 100;
    CHECK(accuracy < move.accuracy, "the selected unforced roll naturally hits with the real accuracy gate");
    const int variance = 217 + witness.next() % 39;
    turn(game, Action::SelectSkill, 0, Action::Skip);
    CHECK(move.pp == pp - 1 && ctx.rng().state() == witness.state() && ctx.rng().draw_count() == witness.draw_count(),
          "one actual PP and exactly the genuine accuracy and variance draws");
    int fixed = 0, red = 0;
    const int damage_events = count_events(ctx, from, [&](const auto& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) return false;
        if (e.damage_kind == int(DamageKind::FIXED)) fixed += e.amount;
        if (e.damage_kind == int(DamageKind::NORMAL)) red += e.amount;
        return true;
    });
    CHECK_EQ(damage_events, 2, "one real fixed event and one real ordinary red event");
    const int heal = pet(ctx, kOwner).hp() - own;
    CHECK(fixed == kBase * (doubled ? 2 : 1) && red > 0 && foe - pet(ctx, kFoe).hp() == fixed + red,
          "the strict half gate changes actual fixed damage, separately from ordinary red");
    CHECK(heal == std::min(max_hp - own, fixed) && ctx.ws.last_heal_amount[kOwner] == heal,
          "the caster restores the actual fixed debit, bounded by missing HP");
    CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == heal;
    }), int(heal > 0), "the event tape records exactly the genuine heal if any");
    std::cout << "1241: hp=" << own << '/' << max_hp << " accuracy=" << accuracy << " variance=" << variance
              << " fixed=" << fixed << " red=" << red << " heal=" << heal << std::endl;
    return {foe, accuracy, red, fixed, heal};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx), timers(ctx.abnormal_status_end_round), rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers && cursor(ctx) == rng, label << ": raw anomaly timers and RNG draws");
    }
};

void test() {
    // This independent real attack only determines the fixture's initial max HP.
    // Every branch starts full and takes its own genuine attack with the same seed.
    Source calibration(fixture(5000), kSeed);
    const int dmg = wound(calibration);
    CHECK(dmg > 2 * kBase, "the incoming sampled damage exceeds the doubled heal");
    const int low = 2 * dmg - 1, at = 2 * dmg, high = 2 * dmg + 1;
    Source mother(fixture(low), kSeed), direct(fixture(low), kSeed), exact(fixture(at), kSeed), above(fixture(high), kSeed);
    for (Source* game : {&mother, &direct, &exact, &above}) {
        const int actual = wound(*game);
        CHECK_EQ(actual, dmg, "independent fixtures observe the same actual incoming red");
    }
    CHECK(pet(mother.context(), kOwner).hp() * 2 == low - 1 && pet(exact.context(), kOwner).hp() * 2 == at &&
              pet(above.context(), kOwner).hp() * 2 == high + 1, "all three boundaries follow real HP, with no synthetic debit");
    const Hit opening = strike(mother, low, true), independent = strike(direct, low, true);
    const Hit equal_hit = strike(exact, at, false), above_hit = strike(above, high, false);
    CHECK(opening == independent && opening.accuracy == equal_hit.accuracy && opening.red == equal_hit.red && equal_hit == above_hit &&
              cursor(mother.context()) == cursor(exact.context()), "only actual fixed damage/healing differs across equal-roll threshold lanes");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "independently reach the real post-drain legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay, kFoe).hp(), opening.prior_hp - opening.red - 2 * kBase,
             "1241 clone retains the actual second half of the doubled fixed hit");
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], 2 * kBase, "the actual doubled healing survives admission too");
    parked.matches(replay, "both real hit and healing histories survive materialization");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling, Action::ChoosePet, 1, Action::Skip);
    CHECK(other.on_stage[kOwner] == 1 && pet(other, kOwner).hp() == low, "a real alternate caster has full HP");
    const auto full = strike(*sibling, low, false);
    CHECK(full.fixed == kBase && full.heal == 0, "the same original skill at full HP still inflicts base fixed damage without healing");
    const Exact alternate(other);
    parked.matches(root, "joint distinct inputs do not change the source");
    parked.matches(replay, "joint distinct inputs leave replay parked");
    const int lost = wound(*fork), lost_direct = wound(direct);
    CHECK(lost == lost_direct && 2 * pet(replay, kOwner).hp() < low, "both actual next enemy attacks recreate strict low HP");
    Exact(direct.context()).matches(replay, "the next wound advances paired real HP and PP identically");
    const Hit repeated = strike(*fork, low, true), straight = strike(direct, low, true);
    CHECK(repeated == straight, "the next actual hit repeats the same fixed debit on both paths");
    Exact(direct.context()).matches(replay, "exact subsequent coeffect-free branch state");
    parked.matches(root, "paired progression did not change source HP, PP or tape");
    alternate.matches(other, "paired progression did not change independent alternate caster");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
