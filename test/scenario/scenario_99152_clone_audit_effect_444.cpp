// Effect 444: full DB move 23466 [444], no effect arguments. Genuine
// attacks first spend finite PP. The attribute HIT drains the opposing
// active pet and independently refills its user's slots before cast cost.
// Fork the resulting decision, replay real rounds, and switch only on a sibling.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Pp = std::array<int, 5>;
constexpr int kOwner = 0, kFoe = 1, kLead = 0, kReserve = 1;
constexpr int kCarrierSlot = 0, kPartialSlot = 1, kRevivedSlot = 2, kUnlimitedSlot = 4;
constexpr int kCarrier = 23466, kBasic = 10037, kOneUse = 13582, kCap = 10526, kOther = 10473;
constexpr unsigned kSeed = 1234u;
constexpr Pp kOwnerInitial{10, 20, 1, 35, -1};
constexpr Pp kFoeInitial{1, 20, 15, 35, -1};
constexpr Pp kReserveInitial{1, 20, 35, 15, 0};
constexpr Pp kOwnerShifted{9, 19, 1, 35, -1};
constexpr Pp kFoeShifted{0, 18, 14, 34, -1};

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kCarrier, kBasic, kOneUse, kCap, kOther}, 220, 100, 8000);
    auto foe = scenario::make_pet(2, "audit fixture", {kOneUse, kBasic, kOther, kCap, kOther}, 100, 100, 8000);
    auto reserve = scenario::make_pet(3, "audit reserve", {kOneUse, kBasic, kCap, kOther, kOther}, 110, 100, 8000);
    // Only the unlimited sentinels and the reserve's empty slot are fixtures.
    // Every finite move starts with its original DB maximum.
    owner.skills[kUnlimitedSlot].pp = -1;
    foe.skills[kUnlimitedSlot].pp = -1;
    reserve.skills[kUnlimitedSlot] = Skills(Skills::EmptyPetTag{});
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side, int roster) { return ctx.seerRobot[side].elfPets[roster]; }

Pp pp(const ElfPet& p) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = p.skills[i].pp;
    return result;
}

using RosterPp = std::array<std::array<Pp, 6>, 2>;
RosterPp roster_pp(const BattleContext& ctx) {
    RosterPp result{};
    for (std::size_t side = 0; side < result.size(); ++side) {
        for (std::size_t slot = 0; slot < result[side].size(); ++slot) {
            result[side][slot] = pp(pet(ctx, side, slot));
        }
    }
    return result;
}

struct Snapshot {
    Checkpoint checkpoint;
    RosterPp roster;
    std::uint64_t draws;
    explicit Snapshot(const BattleContext& ctx)
        : checkpoint(ctx), roster(roster_pp(ctx)), draws(ctx.rng().draw_count()) {}
    void matches(const BattleContext& ctx, const char* label) const {
        CHECK(roster_pp(ctx) == roster, label << ": exact raw roster PP differs");
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
        checkpoint.matches(ctx, label);
    }
};

void check_use(const BattleContext& ctx, std::size_t from, int side, int move, bool attribute) {
    CHECK(ctx.ws.skill_exec_result[side] == SkillExecResult::HIT, "the submitted database move actually hit");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == side && e.skill_id == move &&
               e.used_attribute == attribute;
    }), 1, "the real FSM recorded the exact selected move once");
}

void spend(auto& game, int owner_slot, int foe_slot, const Pp& owner_pp, const Pp& foe_pp) {
    const auto& ctx = game.context();
    const auto& owner = pet(ctx, kOwner, kLead);
    const auto& foe = pet(ctx, kFoe, kLead);
    const int owner_hp = owner.hp(), foe_hp = foe.hp();
    const int round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    auto rng = ctx.rng();
    rng.next();  // Each real must-hit attack consumes its damage draw.
    if (foe_slot >= 0) rng.next();
    submit(game, kOwner, Action::SelectSkill, owner_slot);
    submit(game, kFoe, foe_slot >= 0 ? Action::SelectSkill : Action::Skip, foe_slot >= 0 ? foe_slot : 0);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the ordinary attacks advanced a real round");
    check_use(ctx, from, kOwner, owner.skills[owner_slot].id, false);
    if (foe_slot >= 0) check_use(ctx, from, kFoe, foe.skills[foe_slot].id, false);
    CHECK(foe.hp() < foe_hp && (foe_slot >= 0 ? owner.hp() < owner_hp : owner.hp() == owner_hp),
          "the selected ordinary attacks really dealt damage");
    CHECK(pp(owner) == owner_pp && pp(foe) == foe_pp, "exact native attack PP costs while nonselected slots stay unchanged");
    CHECK(pp(pet(ctx, kFoe, kReserve)) == kReserveInitial, "ordinary attacks do not spend bench PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) { return e.type == EventType::EVENT_PP_REDUCED; }),
             0, "ordinary cast costs are not effect 444 debits");
    CHECK(ctx.rng().state() == rng.state() && ctx.rng().draw_count() == rng.draw_count(), "only genuine damage draws were consumed");
}

void shift(auto& game, const Pp& owner_pp, const Pp& foe_pp, bool switch_foe = false) {
    const auto& ctx = game.context();
    const int target = switch_foe ? kReserve : kLead;
    const auto& owner = pet(ctx, kOwner, kLead);
    const auto& foe = pet(ctx, kFoe, target);
    const auto before = pp(foe);
    const int parked_slot = 1 - target;
    const auto parked = pp(pet(ctx, kFoe, parked_slot));
    const int owner_hp = owner.hp(), foe_hp = foe.hp();
    const int round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    const auto rng = ctx.rng();
    submit(game, kOwner, Action::SelectSkill, kCarrierSlot);
    submit(game, kFoe, switch_foe ? Action::ChoosePet : Action::Skip, switch_foe ? target : 0);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the original carrier advanced one real round");
    CHECK_EQ(ctx.on_stage[kFoe], target, "the drain targets the current opposing pet after any genuine switch");
    check_use(ctx, from, kOwner, kCarrier, true);
    CHECK(owner.hp() == owner_hp && foe.hp() == foe_hp, "the full attribute carrier dealt no damage");
    CHECK(pp(owner) == owner_pp, "444 independently refilled finite owner slots, capped full and skipped unlimited, before its own cost");
    CHECK(pp(foe) == foe_pp && pp(pet(ctx, kFoe, parked_slot)) == parked,
          "444 drained only the actual opposing active pet, clamped finite zero and skipped sentinels");
    int debits = 0;
    for (std::size_t slot = 0; slot < before.size(); ++slot) {
        debits += before[slot] > 0;
        CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
            return e.type == EventType::EVENT_PP_REDUCED && e.target == kFoe && e.actor == -1 &&
                   !e.blocked && e.slot == static_cast<int>(slot) && e.amount == 1;
        }), before[slot] > 0 ? 1 : 0, "one original opposing PP-debit event per positive finite slot only");
    }
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) { return e.type == EventType::EVENT_PP_REDUCED; }),
             debits, "the original primitive emitted no other PP debit events");
    CHECK(ctx.rng().state() == rng.state() && ctx.rng().draw_count() == rng.draw_count(), "must-hit 23466 and 444 consumed no random draws");
}

Pp prepare(Source& game) {
    const auto& ctx = game.context();
    const auto& owner = pet(ctx, kOwner, kLead);
    const auto& foe = pet(ctx, kFoe, kLead);
    const auto& reserve = pet(ctx, kFoe, kReserve);
    const auto& carrier = owner.skills[kCarrierSlot];
    check_native(carrier, 444, {});
    CHECK(carrier.id == kCarrier && carrier.type == SkillType::Attribute && carrier.power == 0 &&
              carrier.priority == 0 && carrier.accuracy == 100 && carrier.must_hit &&
              carrier.maxPP == 10 && carrier.effectBranches().size() == 1,
          "use complete unmodified singleton 23466 with its original DB move rules");
    CHECK(pp(owner) == kOwnerInitial && pp(foe) == kFoeInitial && pp(reserve) == kReserveInitial &&
              reserve.skills[kUnlimitedSlot].id == -1 && reserve.skills[kUnlimitedSlot].maxPP == 0,
          "finite slots start at real DB caps; the explicit unlimited and empty sentinels are present");
    spend(game, kPartialSlot, 0, {10, 19, 1, 35, -1}, {0, 20, 15, 35, -1});
    spend(game, kPartialSlot, kPartialSlot, {10, 18, 1, 35, -1}, {0, 19, 15, 35, -1});
    spend(game, kRevivedSlot, -1, {10, 18, 0, 35, -1}, {0, 19, 15, 35, -1});
    const auto before_shift = pp(owner);
    shift(game, kOwnerShifted, kFoeShifted);
    return before_shift;
}

void test_clone() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const Pp before_shift = prepare(mother);
    CHECK(prepare(direct) == before_shift, "the independent FSM genuinely spent the same finite PP before 444");
    const auto& root = mother.context();
    const auto& restored = pet(root, kOwner, kLead).skills[kPartialSlot];
    CHECK(before_shift[kPartialSlot] == 18 && restored.pp == 19 && restored.pp < restored.maxPP,
          "the MUT target genuinely regained one PP and is still below its native DB cap");
    const Snapshot parked(root);
    parked.matches(direct.context(), "same-seed independent opening reached the exact successful shift decision");

    auto fork = mother.clone();
    // MUT 444: undo only the actual one-point refill of the copied nondefault finite PP slot here.
    const auto& replay = fork->context();
    CHECK_EQ(pp(pet(replay, kOwner, kLead))[kPartialSlot], 19, "444 clone materialized the genuine below-cap owner PP refill");
    parked.matches(replay, "the new clone copied the actual drain, refill, HP, RNG and tape");

    auto sibling = mother.clone();
    const auto& alternate = sibling->context();
    shift(*sibling, {9, 20, 1, 35, -1}, {0, 19, 34, 14, 0}, true);
    parked.matches(root, "the sibling switch and drain did not change the parked source");
    parked.matches(replay, "the sibling did not drain or switch the main replay");
    parked.matches(direct.context(), "the separate sibling did not change independent live play");
    const Snapshot diverged(alternate);

    const auto matched = [&](auto play) {
        const Snapshot direct_before(direct.context());
        play(*fork);
        direct_before.matches(direct.context(), "replay did not advance the independent live game");
        play(direct);
        Snapshot(direct.context()).matches(replay, "exact same-seed real continuation matches the replay");
        parked.matches(root, "further rounds left the source's actual shifted PP unchanged");
        diverged.matches(alternate, "further rounds left the sibling's alternate target and PP unchanged");
    };
    matched([](auto& game) { spend(game, kRevivedSlot, 2, {9, 19, 0, 35, -1}, {0, 18, 13, 34, -1}); });
    matched([](auto& game) { shift(game, {9, 20, 1, 35, -1}, {0, 17, 12, 33, -1}); });
    matched([](auto& game) { shift(game, {9, 20, 1, 35, -1}, {0, 16, 11, 32, -1}); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
}
