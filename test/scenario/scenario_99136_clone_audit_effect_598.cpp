// Effect 598: full DB move 30512 [598:100,2]. Regular attacks spend PP
// into partial, near-cap and empty slots; only a natural HIT restores them.
// Clone after restoration and compare real miss, spend and refill rounds
// against an independent same-seed FSM and a sibling that spends instead.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Pp = std::array<int, 5>;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kCarrierSlot = 0, kPartialSlot = 1, kCapSlot = 2, kRevivedSlot = 3;
constexpr int kCarrier = 30512, kPartial = 10037, kCap = 10526, kSingleUse = 13582, kUntouched = 10473;
constexpr unsigned kSeed = 2u;
constexpr Pp kMax{10, 20, 35, 1, 15};
constexpr Pp kSpent{10, 17, 34, 0, 15};
constexpr Pp kRestored{9, 19, 35, 1, 15};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kCarrier, kPartial, kCap, kSingleUse, kUntouched},
                                          200, 100, 8000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kPartial, kCap, kPartial, kCap, kUntouched},
                                        100, 60, 8000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const BattleContext& ctx, int side) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = pet(ctx, side).skills[i].pp;
    return result;
}

struct Snapshot {
    Checkpoint checkpoint;
    std::uint64_t draws;
    explicit Snapshot(const BattleContext& ctx) : checkpoint(ctx), draws(ctx.rng().draw_count()) {}
    void matches(const BattleContext& ctx, const char* label) const {
        checkpoint.matches(ctx, label);
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
    }
};

void check_attack(const BattleContext& ctx, std::size_t begin, int side, int move, bool hit, int hp_loss) {
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == side && e.skill_id == move;
    }), 1, "the exact DB move was attempted once through the FSM");
    CHECK(ctx.ws.skill_exec_result[side] == (hit ? SkillExecResult::HIT : SkillExecResult::SKILL_INVALID),
          "the selected attack retained its natural hit/miss result");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
        return e.type == (hit ? EventType::EVENT_HIT : EventType::EVENT_SKILL_INVALID) &&
               e.actor == side && e.target == 1 - side;
    }), 1, "the real hit or miss event was emitted exactly once");
    CHECK(hit ? hp_loss > 0 : hp_loss == 0, "only a genuine hit changed the opposing HP");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == side && e.target == 1 - side &&
               e.amount == hp_loss;
    }), hit ? 1 : 0, "the damage ledger matches the HP debit");
}

void play(auto& game, int slot, const Pp& expected, bool hit = true, bool foe_attacks = false) {
    const auto& ctx = game.context();
    const int move = pet(ctx, kOwner).skills[slot].id;
    const int foe_hp = pet(ctx, kFoe).hp(), owner_hp = pet(ctx, kOwner).hp();
    const int round = ctx.roundCount;
    const auto begin = ctx.tape_.samples().size();
    auto foe_pp = pp(ctx, kFoe);
    auto expected_rng = ctx.rng();
    // Natural accuracy for 30512, one damage draw on a hit, no extra draw
    // for the original guaranteed 598 gate. Other attacks are truly must-hit.
    const int draws = (slot == kCarrierSlot) + hit + foe_attacks;
    for (int i = 0; i < draws; ++i) expected_rng.next();
    submit(game, kOwner, Action::SelectSkill, slot);
    submit(game, kFoe, foe_attacks ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the submitted operations advanced one real round");
    check_attack(ctx, begin, kOwner, move, hit, foe_hp - pet(ctx, kFoe).hp());
    if (foe_attacks) {
        --foe_pp[0];
        check_attack(ctx, begin, kFoe, kPartial, true, owner_hp - pet(ctx, kOwner).hp());
    } else CHECK_EQ(pet(ctx, kOwner).hp(), owner_hp, "the skipping foe did not deal damage");
    CHECK(pp(ctx, kOwner) == expected, "exact owner PP by original slot, including the cast's own cost");
    CHECK(pp(ctx, kFoe) == foe_pp, "598 does not touch the foe's genuinely spent PP");
    CHECK(ctx.rng().state() == expected_rng.state() && ctx.rng().draw_count() == expected_rng.draw_count(),
          "ordinary battles consumed only their genuine accuracy and damage draws");
}

Pp prepare(Source& game) {
    const auto& ctx = game.context();
    const auto& owner = pet(ctx, kOwner);
    const auto& carrier = owner.skills[kCarrierSlot];
    check_native(carrier, 598, {100, 2});
    CHECK(carrier.id == kCarrier && carrier.type == SkillType::Special && carrier.power == 130 &&
              carrier.accuracy == 95 && carrier.priority == 0 && !carrier.must_hit && carrier.critical_strike_rate == 0,
          "the full 30512 carrier retains its real accuracy, crit, priority and power");
    CHECK(pp(ctx, kOwner) == kMax, "all finite slots start with DB PP, without fixture edits");
    for (std::size_t i = 0; i < kMax.size(); ++i) {
        CHECK_EQ(owner.skills[i].maxPP, kMax[i], "exact DB cap for each original slot");
        if (i != kCarrierSlot) {
            CHECK(owner.skills[i].must_hit && owner.skills[i].effectBranches().empty(),
                  "the regular slot spender is an untouched attack with no effects");
        }
    }
    play(game, kPartialSlot, {10, 19, 35, 1, 15}, true, true);
    play(game, kPartialSlot, {10, 18, 35, 1, 15});
    play(game, kPartialSlot, {10, 17, 35, 1, 15});
    play(game, kCapSlot, {10, 17, 34, 1, 15});
    play(game, kRevivedSlot, kSpent);
    const auto before_restore = pp(ctx, kOwner);
    play(game, kCarrierSlot, kRestored);
    return before_restore;
}

void test_clone() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto before_restore = prepare(mother);
    CHECK(prepare(direct) == before_restore, "independent live setup spent exactly the same PP before restoration");
    const auto& root = mother.context();
    CHECK(before_restore[kRevivedSlot] == 0 && pp(root, kOwner)[kRevivedSlot] == 1,
          "the MUT target is a real zero-to-one finite PP restore, not a synthetic fixture value");
    const Snapshot parked(root);
    parked.matches(direct.context(), "independent setup reached the same successful restoration decision");

    auto fork = mother.clone();
    // MUT 598: undo only the genuine one-point capped refill of the copied slot here.
    const auto& replay = fork->context();
    CHECK_EQ(pp(replay, kOwner)[kRevivedSlot], 1, "598 clone materialized the genuinely restored one-PP slot");
    parked.matches(replay, "the successful restoration decision copies HP, PP, RNG and tape");

    auto sibling = mother.clone();
    const auto& alternate = sibling->context();
    play(*sibling, kRevivedSlot, {9, 19, 35, 0, 15});
    parked.matches(root, "spending the revived slot on the sibling did not change the source");
    parked.matches(replay, "the sibling did not spend the replay's revived slot or advance its RNG");
    parked.matches(direct.context(), "the sibling did not alter the independent live game");
    const Snapshot diverged(alternate);

    const auto matched = [&](int slot, const Pp& expected, bool hit = true) {
        const Snapshot direct_before(direct.context());
        play(*fork, slot, expected, hit);
        direct_before.matches(direct.context(), "replay did not advance the independent live game");
        play(direct, slot, expected, hit);
        Snapshot(direct.context()).matches(replay, "real same-seed continuation agrees with replay");
        parked.matches(root, "neither continuation modified the original restoration decision");
        diverged.matches(alternate, "neither continuation changed the already-diverged sibling");
    };
    // Seed 2 puts the next natural accuracy draw on a miss. It costs PP
    // without restoring the still-partial slot. The next landed cast refills
    // both that slot and the newly exhausted one, before paying its own cost.
    matched(kCarrierSlot, {8, 19, 35, 1, 15}, false);
    matched(kRevivedSlot, {8, 19, 35, 0, 15});
    matched(kCarrierSlot, {9, 20, 35, 1, 15});
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
}
