// 1672: real 37642 [1672:320]. The original direct HP debit is separate
// from ordinary red and from the actual (possibly capped) owner heal.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1672, kAmount = 320;
constexpr int kMove = 37642, kHeal = 20309, kBasic = 10037, kOwnMax = 4500;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture(int foe_attack = 900) {
    const auto owner = scenario::make_pet(1, "audit owner", {kMove, kHeal, kBasic, kBasic, kBasic}, 200, 150, kOwnMax);
    const auto foe = scenario::make_pet(2, "audit target", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, foe_attack, 6500);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, foe_attack, 6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

void turn(auto& game, Action a, int own_slot, Action b, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game, kOwner, a, own_slot);
    submit(game, kFoe, b, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "actual committed choices reach the following decision");
}

int wound(auto& game) {
    const auto& ctx = game.context();
    const int hp = pet(ctx, kOwner).hp(), pp = pet(ctx, kFoe).skills[0].pp;
    turn(game, Action::Skip, 0, Action::SelectSkill);
    const int missing = hp - pet(ctx, kOwner).hp();
    CHECK(missing > 0 && pet(ctx, kFoe).skills[0].pp == pp - 1,
          "a complete real red attack spends its finite PP and actually wounds the drain caster");
    return missing;
}

void recover_or_wait(auto& game, bool heal, bool swap = false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[1];
    const int pp = move.pp, hp = pet(ctx, kOwner).hp();
    const auto rng = cursor(ctx);
    check_native(move, 43, {3});
    CHECK(move.id == kHeal && move.must_hit && hp < kOwnMax, "actual 20309 is a deterministic heal on missing HP");
    turn(game, heal ? Action::SelectSkill : Action::Skip, 1, swap ? Action::ChoosePet : Action::Skip, 1);
    CHECK(move.pp == pp - int(heal) && pet(ctx, kOwner).hp() == (heal ? kOwnMax : hp) && ctx.on_stage[kFoe] == int(swap) &&
              cursor(ctx) == rng, "real heal or idle and optional actual foe switch preserve the RNG cursor");
}

struct Hit {
    int prior_foe, accuracy, red, debit, healed;
    bool operator==(const Hit&) const = default;
};

Hit strike(auto& game, int debit, int healed) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, kEffect, {kAmount});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.accuracy == 95 && move.power == 100 &&
              !move.must_hit && move.priority == 0 && move.maxPP == 20 && move.carryEffects.empty() &&
              move.critical_strike_rate == 0 && Skills(kMove).critical_strike_rate == 6.25f,
          "real 37642 uses the complete original 95-percent attack, priority and finite PP (12-25 DB base crit 1/16, ctx pinned 0)");
    const int own = pet(ctx, kOwner).hp(), foe = pet(ctx, kFoe).hp(), pp = move.pp;
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next() % 100;
    CHECK(accuracy < move.accuracy, "the selected deterministic seed is an actual natural hit through the unchanged gate");
    const int variance = 217 + witness.next() % 39;
    const auto from = ctx.tape_.samples().size();
    turn(game, Action::SelectSkill, 0, Action::Skip);
    CHECK(move.pp == pp - 1 && ctx.rng().state() == witness.state() && ctx.rng().draw_count() == witness.draw_count(),
          "one finite PP, natural hit and damage rolls reconcile exactly");
    const auto& h = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
    CHECK(h.valid && h.actor == kOwner && h.kind == int(DamageKind::NORMAL) && h.amount > 0 &&
              h.amount == ctx.resolvedDamage.final,
          "original red is recorded independently of the direct debit");
    CHECK_EQ(foe - pet(ctx, kFoe).hp() - h.amount, debit, "1672's original direct HP debit does not enter the red ledger");
    CHECK_EQ(pet(ctx, kOwner).hp() - own, healed, "actual drain heals within the caster's available capacity");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], healed, "post-action workspace records the actual heal, not requested debit");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.target != kFoe) return false;
        CHECK(e.actor == kOwner && e.damage_kind == int(DamageKind::NORMAL) && e.amount == h.amount,
              "the original direct deduction did not emit a separate pink/true damage event");
        return true;
    }), 1, "exactly one genuine ordinary red event");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == healed;
    }), int(healed > 0), "the tape contains exactly the original capped restoration if any");
    std::cout << "1672: accuracy=" << accuracy << " variance=" << variance << " red=" << h.amount
              << " debit=" << debit << " healed=" << healed << std::endl;
    return {foe, accuracy, h.amount, debit, healed};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx), timers(ctx.abnormal_status_end_round), rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers && cursor(ctx) == rng, label << ": actual raw timers and draw count");
    }
};

void test() {
    Source mother(fixture(), kSeed), direct(fixture(), kSeed), full(fixture(), kSeed), capped(fixture(350), kSeed);
    for (Source* game : {&mother, &direct, &full}) {
        CHECK(wound(*game) > kAmount, "a genuine attack leaves enough missing HP for full restoration");
        recover_or_wait(*game, game == &full);
    }
    const int gap = wound(capped);
    CHECK(gap < kAmount, "the lower-attack real opponent leaves a strictly smaller healing capacity");
    recover_or_wait(capped, false);
    const auto opening = strike(mother, kAmount, kAmount);
    CHECK(opening == strike(direct, kAmount, kAmount), "independent real play reaches the identical post-drain decision");
    const auto neutral = strike(full, 0, 0), small = strike(capped, kAmount, gap);
    CHECK(opening.accuracy == neutral.accuracy && opening.red == neutral.red && opening.red == small.red &&
              cursor(mother.context()) == cursor(full.context()) && cursor(mother.context()) == cursor(capped.context()),
          "the same red roll distinguishes full-HP suppression and the cap on healing, not the debit");

    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "paired real HP, PP, ledgers and RNG at the next decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay, kFoe).hp(), opening.prior_foe - opening.red - kAmount,
             "1672 clone retains the actual direct debit in addition to red");
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], kAmount, "the actual separate heal survived admission");
    parked.matches(replay, "admitted fork preserves both actual HP changes");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    recover_or_wait(*sibling, true, true);
    const auto alternative = strike(*sibling, 0, 0);
    CHECK(other.on_stage[kFoe] == 1 && alternative.debit == 0 && pet(other, kOwner).hp() == kOwnMax &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root, kFoe).hp(),
          "actual heal and target switch suppress the next debit but preserve the old target's actual damage");
    const Exact switched(other);
    parked.matches(root, "divergent actions do not change the original decision");
    parked.matches(replay, "divergent actions do not affect the replay");
    const Exact before(direct.context());
    const int damage = wound(*fork);
    before.matches(direct.context(), "only replay advances the opponent action");
    CHECK_EQ(wound(direct), damage, "same-seed authentic second wound is identical");
    Exact(direct.context()).matches(replay, "actual next incoming damage and PP match");
    const int gap_again = kOwnMax - pet(replay, kOwner).hp();
    CHECK(gap_again > kAmount, "the real caster is wounded again beyond the fixed debit");
    CHECK(strike(*fork, kAmount, kAmount) == strike(direct, kAmount, kAmount), "paired authentic drain recurs after wounding");
    Exact(direct.context()).matches(replay, "exact post-drain continuation");
    parked.matches(root, "neither paired progression changes the original");
    switched.matches(other, "paired progression leaves the actual alternate target branch untouched");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
