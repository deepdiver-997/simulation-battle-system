// Effect 37: DB move 10168 carries only [37:2,2], printed power 55.
// Its live SKILL_EFFECT checks current HP strictly below max HP / 2:
// exactly half stays 55, one HP below becomes 110. Audit the retained power
// view and the pre-pipeline red ledger, not just relative HP loss.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 10168;
constexpr int kEffect = 37;
constexpr int kAttack = 10037;
constexpr int kHeal = 20309;
constexpr int kPower = 55;
constexpr int kDivisor = 2;
constexpr int kMultiplier = 2;
constexpr int kMaxHp = 1200;
constexpr int kHalfHp = kMaxHp / kDivisor;
constexpr int kHealAmount = kMaxHp / 3;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture(int initial_hp) {
    auto owner = scenario::make_pet(1, "audit caster", {kMove, kHeal, kAttack, kAttack, kAttack},
                                    200, 100, kMaxHp);
    owner.hp() = initial_hp;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                            160, 100, kMaxHp);
    const auto foe = scenario::make_pet(3, "audit foe", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                        120, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Physical && skill.power == kPower && !skill.must_hit &&
              skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 25 && skill.carryEffects.empty(),
          "use the full DB skill 10168 with its original accuracy and base power");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is present at selection");
    const auto& effect = check_native(skill, kEffect, {kDivisor, kMultiplier});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "37 is the only native one-shot HIT clause");
}

void check_power(const BattleContext& ctx, int expected) {
    const auto& view = ctx.ws.skill_power_view[kOwner];
    CHECK_EQ(view.value, expected, "ws retains the effective power resolved by the real 37 attack");
    CHECK(!view.rewritten, "the redamage pass consumed the rewrite flag without losing effective power");
}

void check_workspace(const BattleContext& expected, const BattleContext& actual) {
    for (int side = 0; side < 2; ++side) {
        CHECK_EQ(actual.ws.skill_power_view[side].value, expected.ws.skill_power_view[side].value,
                 "the resolved power views agree with direct play");
        CHECK_EQ(actual.ws.skill_power_view[side].rewritten, expected.ws.skill_power_view[side].rewritten,
                 "rewrite flags agree with direct play");
        CHECK_EQ(actual.ws.raw_attack_damage[side], expected.ws.raw_attack_damage[side],
                 "raw red ledgers agree with direct play");
    }
}

struct BeforeAttack {
    std::size_t begin;
    int owner_hp;
    int foe_hp;
    int pp;

    explicit BeforeAttack(const BattleContext& ctx)
        : begin(ctx.tape_.samples().size()), owner_hp(pet(ctx, kOwner).hp()), foe_hp(pet(ctx, kFoe).hp()),
          pp(pet(ctx, kOwner).skills[0].pp) {}
};

int check_attack(const BattleContext& ctx, BeforeAttack before, int expected_power) {
    CHECK_EQ(pet(ctx, kOwner).hp(), before.owner_hp, "the owner kept the probed HP throughout the attack round");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, before.pp - 1, "one PP paid for the original carrier");
    CHECK_EQ(pet(ctx, kOwner).skills[0].power, kPower, "37 rewrites the view, never the printed skill power");
    CHECK_EQ(count_events(ctx, before.begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_SKILL_USED && event.actor == kOwner && event.target == kFoe &&
               event.skill_id == kMove && !event.used_attribute;
    }), 1, "one real 10168 use");
    check_power(ctx, expected_power);
    const int raw = ctx.ws.raw_attack_damage[kOwner];
    const auto& damage = ctx.resolvedDamage;
    CHECK(raw > 0 && damage.isRed && damage.attackerId == kOwner && damage.defenderId == kFoe,
          "the original pre-pipeline ledger contains the real attack's red damage");
    CHECK(ctx.ws.guard_detect_happened[kFoe], "chain-head detection sampled the red result");
    CHECK_EQ(ctx.ws.guard_detect_damage[kFoe], raw, "the detector observed the same raw red amount");
    CHECK_EQ(damage.base, raw, "damage snapshot base and the final raw ledger agree after power recalculation");
    CHECK_EQ(damage.final, raw, "this fixture has no other damage modifiers");
    CHECK_EQ(before.foe_hp - pet(ctx, kFoe).hp(), raw, "actual HP loss equals original red damage");
    CHECK_EQ(count_events(ctx, before.begin, [&](const BattleEvent& event) {
        if (event.type != EventType::EVENT_TAKE_DAMAGE || event.actor != kOwner || event.target != kFoe) return false;
        CHECK_EQ(event.damage_kind, static_cast<int>(DamageKind::NORMAL), "37 changes red rather than appending damage");
        CHECK_EQ(event.amount, raw, "one red event accounts for the actual ledger and HP loss");
        return true;
    }), 1, "the variable-power result landed exactly once");
    return raw;
}

int open(Source& source, int initial_hp, int expected_power) {
    auto& ctx = source.context();
    check_carrier(pet(ctx, kOwner).skills[0]);
    check_native(pet(ctx, kOwner).skills[1], 43, {3});
    CHECK_EQ(pet(ctx, kOwner).numericalBase[NumericalPropertyIndex::HP], kMaxHp, "the half-HP denominator is fixed");
    CHECK_EQ(pet(ctx, kOwner).hp(), initial_hp, "start exactly at half or one HP below");
    const BeforeAttack before(ctx);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    return check_attack(ctx, before, expected_power);
}

int test_boundary(int initial_hp, int initial_power) {
    Source mother(fixture(initial_hp), kSeed);
    Source direct(fixture(initial_hp), kSeed);
    const int initial_red = open(mother, initial_hp, initial_power);
    CHECK_EQ(open(direct, initial_hp, initial_power), initial_red, "independent same-seed opening produced identical red damage");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same legal post-attack decision");

    // MUT: skip BattleCloneFieldOrdinal::ws on this materialization only.
    // check_power below is before generic comparison and the next round reset.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_power(replay, initial_power);
    CHECK_EQ(replay.ws.raw_attack_damage[kOwner], initial_red, "clone retained the nonzero original red ledger");
    check_workspace(root, replay);
    parked.matches(replay, "post-hit fork inherited the exact workspace and result");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling switched to the reserve");
    check_power(switched, -1);
    CHECK_EQ(switched.ws.raw_attack_damage[kOwner], 0, "sibling reset only its own ledger");
    parked.matches(root, "switch and reset did not advance the mother");
    parked.matches(replay, "switch and reset did not reach the other fork");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not advance the parked mother");
        check_power(root, initial_power);
        CHECK_EQ(root.ws.raw_attack_damage[kOwner], initial_red, "fork reset did not clear the source ledger");
        sibling_parked.matches(switched, "the switched sibling stayed at its own decision");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "independent same-seed replay agrees after each input");
        check_workspace(direct.context(), replay);
    };
    const auto attack_again = [&](int expected_power) {
        const BeforeAttack before(replay);
        both(kOwner, Action::SelectSkill);
        both(kFoe, Action::Skip);
        fresh_decision(replay);
        return check_attack(replay, before, expected_power);
    };
    const int start = replay.roundCount;
    CHECK_EQ(pet(replay, kOwner).hp(), initial_hp, "the fork starts at the exact original boundary probe");
    (void)attack_again(initial_power);
    CHECK_EQ(replay.roundCount, start + 1, "the threshold replay completed one real round");

    const int hp_before = pet(replay, kOwner).hp();
    const int heal_pp = pet(replay, kOwner).skills[1].pp;
    const auto heal_begin = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, start + 2, "the real heal advanced the second replay round");
    CHECK_EQ(pet(replay, kOwner).hp(), hp_before + kHealAmount, "the native heal crossed half with no fixture mutation");
    CHECK_EQ(pet(replay, kOwner).skills[1].pp, heal_pp - 1, "the native heal spent PP");
    CHECK_EQ(count_events(replay, heal_begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_HEAL_RESTORED && event.target == kOwner && event.amount == kHealAmount;
    }), 1, "a real restoration event explains the threshold change");
    CHECK_EQ(replay.ws.raw_attack_damage[kOwner], 0, "the attribute heal left no red damage in the new workspace");

    CHECK(pet(replay, kOwner).hp() > kHalfHp, "now above the strict threshold");
    (void)attack_again(kPower);
    CHECK_EQ(replay.roundCount, start + 3, "the next real attack re-evaluated the live HP at base power");
    const int pp = pet(replay, kOwner).skills[0].pp;
    both(kOwner, Action::Skip);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_power(replay, -1);
    CHECK_EQ(replay.ws.raw_attack_damage[kOwner], 0, "the skipped round cleared the red ledger");
    CHECK_EQ(pet(replay, kOwner).skills[0].pp, pp, "the skipped round spent no attack PP");
    return initial_red;
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    const int below = test_boundary(kHalfHp - 1, kPower * kMultiplier);
    const int equal = test_boundary(kHalfHp, kPower);
    CHECK(below > equal, "one HP below half yields more original red damage than the equal-HP cast");
}
