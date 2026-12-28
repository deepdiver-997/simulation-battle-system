// Effect 1568: 35313 is the untouched DB carrier. Raw [1544,1568] has no
// arguments. Current loading has no native/carry/selection/custom-program
// entry for 1544, and the legacy parser cannot express its shield-priority
// template. Assert the full raw chain AND the naturally assembled 1568 HIT
// node; do not strip a clause or claim to test 1544's unimplemented behavior.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kUnassembled = 1544;
constexpr int kEffect = 1568;
constexpr int kMove = 35313;
constexpr int kBasic = 10037;
constexpr int kAccuracy = 95;
constexpr int kShield = 650;
constexpr int kFixtureShieldSource = 9001;
constexpr int kMaxHp = 2200;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kBasic, kBasic, kBasic, kBasic},
                                           200, 100, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit target", {kBasic, kBasic, kBasic, kBasic, kBasic},
                                        100, 80, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic},
                                            90, 80, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Physical && skill.power == 130 &&
              skill.accuracy == kAccuracy && !skill.must_hit && skill.priority == 0 && skill.maxPP == 10 &&
              skill.carryEffects.empty(), "use the complete unchanged DB carrier, including its actual accuracy");
    const auto& raw = skill.rawEffectRecords();
    CHECK(raw.size() == 2 && raw[0].effect_id == kUnassembled && raw[1].effect_id == kEffect &&
              raw[0].args.empty() && raw[1].args.empty(), "1544 remains in the raw chain alongside 1568");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "1544 is not naturally assembled as a selection hook");
    const auto& e = check_native(skill, kEffect, {});
    CHECK(skill.effectBranches().size() == 1 && e.left_round == 0 &&
              e.logic == EffectFactory::getInstance().getEffect(kEffect).logic &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the engine naturally assembles only native 1568; no test-side branch editing");
}

void seed_shield(Source& battle) {
    auto& ctx = battle.context();
    // Seed a real durable shield layer, not a damage hook or a mock ignore flag.
    ctx.getPet(kFoe).shield_bank_.add(0, kShield, kFixtureShieldSource, 0);
    CHECK_EQ(ctx.getPet(kFoe).shield_bank_.total(), kShield, "the real shield is live before the first attack");
    CHECK_EQ(ctx.getPet(kFoe).hood_bank_.total(), 0, "fixture uses a red-damage shield, not a pink barrier");
}

struct Damage { int base; int landed; };

Damage attack(const BattleContext& ctx, bool ignores, auto run_round) {
    const int skill = ignores ? kMove : kBasic;
    const int slot = ignores ? 0 : 1;
    const int pp = active(ctx, kOwner).skills[slot].pp;
    const int before_hp = active(ctx, kFoe).hp();
    const int before_shield = active(ctx, kFoe).shield_bank_.total();
    const int round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    auto oracle = ctx.rng();
    if (ignores) CHECK(oracle.next() % 100 < kAccuracy, "the real 95% carrier hits with the seeded draw");
    (void)oracle.next(); // Normal red-damage variance, independent of any shield result.

    run_round();
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real attack completed one full round");
    CHECK_EQ(active(ctx, kOwner).skills[slot].pp, pp - 1, "the original DB move spent PP");
    CHECK_EQ(count_events(ctx, from, [skill](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == skill;
    }), 1, "the FSM actually used the expected attack");
    CHECK(ctx.rng().state() == oracle.state() && ctx.rng().draw_count() == oracle.draw_count(),
          "the actual hit/variance draws match the local RNG oracle");
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], 0, "no 1544 priority is synthesized even against a shield");
    CHECK_EQ(ctx.ws.ignore_shield[kOwner], ignores, "only the real 1568 writes the current attack's ignore-shield flag");
    CHECK(!ctx.ws.ignore_shield[kFoe], "1568 does not write the opposing flag");
    const int red = ctx.resolvedDamage.final;
    CHECK(ctx.resolvedDamage.isRed && ctx.resolvedDamage.attackerId == kOwner && ctx.resolvedDamage.defenderId == kFoe &&
              red > 0 && red < before_hp, "the real red pipeline produced a nonlethal hit before shield absorption");
    const int landed = before_hp - active(ctx, kFoe).hp();
    if (ignores) {
        CHECK_EQ(landed, red, "1568 passes the entire real red result to target HP");
        CHECK_EQ(active(ctx, kFoe).shield_bank_.total(), before_shield, "1568 bypasses rather than consuming shield points");
    } else {
        CHECK(before_shield > red, "ordinary attack probe has a live shield big enough to absorb all red damage");
        CHECK_EQ(landed, 0, "ordinary red attack into the live shield does not reach HP");
        CHECK_EQ(active(ctx, kFoe).shield_bank_.total(), before_shield - red,
                 "ordinary attack really consumes shield points rather than missing");
    }
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE) return false;
        CHECK(e.actor == kOwner && e.target == kFoe && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                  e.amount == landed && e.state == static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE),
              "the landed HP hit is normal attack damage, not true or pink damage");
        return true;
    }), ignores ? 1 : 0, "only real HP damage generates the take-damage event");
    return {red, landed};
}

Damage first_attack(Source& battle) {
    check_carrier(active(battle.context(), kOwner).skills[0]);
    return attack(battle.context(), true, [&] {
        submit(battle, kOwner, Action::SelectSkill);
        submit(battle, kFoe, Action::Skip);
    });
}

void test_ignore_shield() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    Source no_shield(fixture(), kSeed);
    seed_shield(mother);
    seed_shield(direct);
    const auto bypassed = first_attack(mother);
    CHECK_EQ(first_attack(direct).landed, bypassed.landed, "independent same-seed shielded attack has the same HP loss");
    const auto clear = first_attack(no_shield);
    CHECK_EQ(clear.base, bypassed.base, "the same seeded attack has the same red result without a shield");
    CHECK_EQ(clear.landed, bypassed.landed, "a present shield does not reduce this carrier's real HP loss");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct FSM reached the same post-bypass decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(replay.ws.ignore_shield[kOwner], "1568 clone retained the attacker's true ws.ignore_shield flag");
    CHECK_EQ(active(replay, kFoe).shield_bank_.quantity_of(kFixtureShieldSource), kShield,
             "the cloned target retained the original shield layer and points");
    check_carrier(active(replay, kOwner).skills[0]);
    parked.matches(replay, "the clone inherited the full post-bypass state");

    auto sibling = mother.clone();
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    submit(*sibling, kOwner, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kFoe], 1, "only the sibling switched targets");
    CHECK_EQ(active(swapped, kFoe).hp(), kMaxHp, "the reserve did not inherit the old target's lost HP");
    CHECK_EQ(active(swapped, kFoe).shield_bank_.total(), 0, "the reserve did not inherit the old target's shield");
    CHECK(!swapped.ws.ignore_shield[kOwner], "the switched branch started a new round without bypass");
    parked.matches(root, "the sibling's switch did not change the mother");
    parked.matches(replay, "the sibling's switch did not change the replay fork");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(root, "fork input did not advance the parked source");
        CHECK(root.ws.ignore_shield[kOwner], "source still retains its last attack's true flag");
        switched.matches(swapped, "fork input did not advance the switched sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed independent FSM agrees after each input");
        CHECK_EQ(replay.ws.ignore_shield[kOwner], direct.context().ws.ignore_shield[kOwner], "ignore-shield flags agree");
    };
    attack(replay, false, [&] {
        both(kOwner, Action::SelectSkill, 1);
        both(kFoe, Action::Skip);
    });
    attack(replay, true, [&] {
        both(kOwner, Action::SelectSkill, 0);
        both(kFoe, Action::Skip);
    });
    CHECK_EQ(replay.roundCount, start + 2, "two full replay rounds proved reset and a fresh real bypass");
    fresh_decision(direct.context());
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ignore_shield();
}
