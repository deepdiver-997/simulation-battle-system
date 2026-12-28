// Effect 49: original 20059 [49:50] stacks real permanent shield entries
// up to the bank cap. Clone a genuinely depleted first entry alongside untouched entries.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 20059, kWeak = 10004, kStrong = 10140, kMixed = 19781;
constexpr int kShield = 50, kLayers = ShieldBank::kMaxShields;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kWeak, kWeak, kWeak, kWeak}, 200, 100, 4000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kWeak, kWeak, kWeak, kWeak, kWeak}, 180, 100, 4000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kWeak, kStrong, kMixed, kWeak, kWeak}, 100, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void hit(auto& fight, int slot, bool switch_owner = false) {
    const auto& ctx = fight.context();
    const int target = switch_owner ? 1 : ctx.on_stage[kOwner];
    const auto& before_pet = ctx.seerRobot[kOwner].elfPets[target];
    const int hp = before_pet.hp(), bank = before_pet.shield_bank_.quantity_of(49), count = before_pet.shield_bank_.count();
    const int pp = pet(ctx, kFoe).skills[slot].pp;
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, switch_owner ? Action::ChoosePet : Action::Skip, switch_owner ? 1 : 0);
    submit(fight, kFoe, Action::SelectSkill, slot);
    fresh_decision(ctx);
    const int raw = ctx.ws.raw_attack_damage[kFoe];
    CHECK(ctx.on_stage[kOwner] == target && raw > 0 && pet(ctx, kFoe).skills[slot].pp == pp - 1,
          "the opposing whole original attack hit the real target and spent PP");
    const int absorbed = std::min(raw, bank);
    const int first = count > 0 ? bank - (count - 1) * kShield : 0;
    const int depleted = count > 0 && absorbed >= first ? 1 + (absorbed - first) / kShield : 0;
    const int pink = slot == 2 ? 250 : 0;
    CHECK_EQ(pet(ctx, kOwner).shield_bank_.count(), count - depleted, "genuine red damage exhausts exact shield entries in original order");
    CHECK_EQ(pet(ctx, kOwner).shield_bank_.quantity_of(49), bank - absorbed, "the exact original source-49 remainder responds only to red");
    CHECK_EQ(pet(ctx, kOwner).hp(), hp - (raw - absorbed) - pink, "remaining red and the unabsorbed genuine pink reconcile actual HP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SHIELD_BROKEN && e.actor == kFoe && e.target == kOwner;
    }), depleted > 0 ? 1 : 0, "the real attack reports a shield break when it exhausted one or more entries");
}

int prepare(Source& fight) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 49, {kShield});
    check_native(pet(ctx, kFoe).skills[2], 93, {100, 250});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit && move.priority == 0,
          "use the original full 20059 carrier with its genuine hit rules");
    CHECK(move.pp > kLayers, "the original skill has enough finite PP to probe the true bank cap");
    for (int i = 1; i <= kLayers + 1; ++i) {
        const int pp = move.pp;
        submit(fight, kOwner, Action::SelectSkill);
        submit(fight, kFoe, Action::Skip);
        fresh_decision(ctx);
        const auto& bank = pet(ctx, kOwner).shield_bank_;
        CHECK(move.pp == pp - 1 && bank.count() == std::min(i, kLayers) &&
                  bank.quantity_of(49) == std::min(i, kLayers) * kShield,
              "real casts add distinct same-source entries until the bank cap, retaining all existing shield points");
    }
    hit(fight, 0);
    const auto& bank = pet(ctx, kOwner).shield_bank_;
    const int remaining_first = bank.quantity_of(49) - (kLayers - 1) * kShield;
    CHECK(bank.count() == kLayers && bank.total() == bank.quantity_of(49) && remaining_first > 0 && remaining_first < kShield,
          "park only after an actual weak hit partially consumes the oldest original entry");
    return remaining_first;
}

void test_layers() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int remaining_first = prepare(mother), straight_first = prepare(direct);
    CHECK_EQ(straight_first, remaining_first, "both independently played shield banks retained the same true partial first layer");
    const auto& root = mother.context();
    const int parked_bank = pet(root, kOwner).shield_bank_.quantity_of(49);
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both actual stacking sequences agree at the legal partial-shield decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay, kOwner).shield_bank_.quantity_of(49), parked_bank, "49 clone materialized the actual same-source shield stack and partial remainder");
    CHECK_EQ(pet(replay, kOwner).shield_bank_.count(), kLayers, "each original layer was copied, not flattened into a single entry");
    parked.matches(replay, "clone preserves true shield layers, HP, PP and tape");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    hit(*sibling, 1, true);
    CHECK(other.on_stage[kOwner] == 1 && pet(other, kOwner).shield_bank_.empty() &&
              pet(root, kOwner).shield_bank_.quantity_of(49) == parked_bank,
          "genuinely switching redirects the red hit to a distinct unshielded pet");
    parked.matches(root, "the alternate recipient did not consume any original layer");
    parked.matches(replay, "the alternate recipient did not advance replay");
    const Checkpoint switched(other);

    for (int slot : {2, 1, 1, 1, 1}) {
        const Checkpoint control(direct.context());
        hit(*fork, slot);
        control.matches(direct.context(), "the copied bank cannot advance its independent control");
        parked.matches(root, "depleting one branch's real shields did not change the original");
        switched.matches(other, "the alternate target remains independent");
        hit(direct, slot);
        Checkpoint(direct.context()).matches(replay, "true HP, stages, PP, buckets, RNG and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
    CHECK(pet(replay, kOwner).shield_bank_.empty(), "real damage in the copied branch eventually depletes the whole original stack");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_layers();
}
