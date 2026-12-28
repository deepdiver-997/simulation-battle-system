// Effect 1012: the complete DB skill 31280 grants a 200-point shield only
// after transferring an actual positive stage. Normal attacks deplete that shield.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 1012;
constexpr int kMove = 31280;
constexpr int kBoost = 20010;
constexpr int kWeak = 10004;
constexpr int kBasic = 10037;
constexpr int kShield = 200;
constexpr int kAttack = 0;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 3500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBoost, kWeak, kBasic, kBasic, kBasic}, 100, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int shields_broken(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SHIELD_BROKEN && e.actor == kFoe && e.target == kOwner;
    });
}

void check_attack(const BattleContext& ctx, int hp, int bank, std::size_t from) {
    const int incoming = ctx.ws.raw_attack_damage[kFoe];
    CHECK(incoming > 0, "a real opposing attack landed on the in-stage pet");
    const int consumed = std::min(incoming, bank);
    CHECK_EQ(pet(ctx, kOwner).shield_bank_.quantity_of(kEffect), bank - consumed, "red damage depletes the real 1012 shield first");
    CHECK_EQ(pet(ctx, kOwner).hp(), hp - (incoming - consumed), "only red damage beyond the shield is subtracted from real HP");
    CHECK_EQ(shields_broken(ctx, from), bank > 0 && bank == consumed ? 1 : 0, "exactly the hit exhausting the real shield emits its break");
}

int prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, kEffect, {kShield});
    check_native(pet(ctx, kFoe).skills[0], 4, {kAttack, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.priority == 3 &&
              move.accuracy == 100 && !move.must_hit && move.critical_strike_rate == 0.0f,
          "use the original whole skill, including its original red damage and priority");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kAttack], 2, "the actual Swords Dance establishes a transferable stage");
    const int pp = move.pp;
    const int target_hp = pet(ctx, kFoe).hp();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).hp() < target_hp, "the true 1012 carrier hit and spent PP");
    CHECK(ctx.ability_levels[kOwner][kAttack] == 2 && ctx.ability_levels[kFoe][kAttack] == 0,
          "the source and destination stages show an actual successful transfer");
    CHECK(pet(ctx, kOwner).shield_bank_.total() == kShield &&
              pet(ctx, kOwner).shield_bank_.quantity_of(kEffect) == kShield,
          "successful transfer grants exactly one real 200-point shield from 1012");
    const int hp = pet(ctx, kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    check_attack(ctx, hp, kShield, from);
    const int remaining = pet(ctx, kOwner).shield_bank_.quantity_of(kEffect);
    CHECK(remaining > 0 && remaining < kShield && pet(ctx, kOwner).shield_bank_.total() == remaining,
          "park only after real red damage partially consumed the specific shield");
    return remaining;
}

void test_shield() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int remaining = prepare(mother);
    const int control_remaining = prepare(direct);
    CHECK_EQ(control_remaining, remaining, "direct play reached the same partially consumed original shield");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "real pre-clone HP, stages, PP, buckets and tape agree");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay, kOwner).shield_bank_.quantity_of(kEffect), remaining,
             "1012 clone materialized the true partially consumed shield from its original source");
    parked.matches(replay, "the clone reproduced the complete parked decision");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int reserve_hp = other.seerRobot[kOwner].elfPets[1].hp();
    const auto alternate_from = other.tape_.samples().size();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill, 2);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the separate branch changed the recipient of the attack");
    check_attack(other, reserve_hp, 0, alternate_from);
    CHECK(other.seerRobot[kOwner].elfPets[0].hp() == pet(root, kOwner).hp() &&
              pet(root, kOwner).shield_bank_.quantity_of(kEffect) == remaining,
          "the switched target did not damage the original pet or spend the mother's shield");
    parked.matches(root, "sibling switch and hit cannot advance the mother");
    parked.matches(replay, "the sibling did not spend the replay's shield");
    const Checkpoint switched(other);

    const auto both = [&](Action owner, Action foe, int foe_slot) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe, foe_slot);
        fresh_decision(replay);
        control.matches(direct.context(), "replay did not advance the independent direct run");
        parked.matches(root, "shield changes in the replay cannot advance the parked mother");
        switched.matches(other, "the sibling's real switch and red hit stayed independent");
        CHECK_EQ(pet(root, kOwner).shield_bank_.quantity_of(kEffect), remaining, "the parked original source retained its exact remainder");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe, foe_slot);
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, stages, buckets, RNG and tape match direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
        CHECK_EQ(pet(replay, kOwner).shield_bank_.quantity_of(kEffect),
                 pet(direct.context(), kOwner).shield_bank_.quantity_of(kEffect), "exact source-specific shield amounts agree");
    };

    bool penetrated = false;
    for (int hit = 0; hit < 5; ++hit) {
        const int hp = pet(replay, kOwner).hp();
        const int bank = pet(replay, kOwner).shield_bank_.quantity_of(kEffect);
        const auto from = replay.tape_.samples().size();
        both(Action::Skip, Action::SelectSkill, 2);
        check_attack(replay, hp, bank, from);
        if (bank > 0 && pet(replay, kOwner).hp() < hp) penetrated = true;
    }
    CHECK(penetrated && pet(replay, kOwner).shield_bank_.total() == 0, "a later genuine red hit depleted and passed the copied shield");
    const int hp = pet(replay, kFoe).hp();
    const int pp = pet(replay, kOwner).skills[0].pp;
    both(Action::SelectSkill, Action::Skip, 0);
    CHECK(pet(replay, kFoe).hp() < hp && pet(replay, kOwner).skills[0].pp == pp - 1 &&
              replay.ability_levels[kFoe][kAttack] == 0 && pet(replay, kOwner).shield_bank_.total() == 0,
          "an actual hit with no positive stage to transfer spends PP but grants no shield");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_shield();
}
