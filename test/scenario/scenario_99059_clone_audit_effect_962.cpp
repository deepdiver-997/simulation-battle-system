// Effect 962: unchanged DB move 24997 retains [962:1; 532:4,3; 693:2,100].
// stat_dispel.cpp checks all six authoritative stages (including Accuracy):
// no positive stage doubles the gain; any positive stage leaves the base gain.
// Keep the actual 532 pink/heal and 693 extra-red windows running in the FSM.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kBoost = 962;
constexpr int kSustain = 532;
constexpr int kAmp = 693;
constexpr int kMove = 24997;
constexpr int kBasic = 10037;
constexpr int kAccuracyMove = 20021;
constexpr int kOwnerMax = 1200;
constexpr int kInitialHp = 150;
constexpr int kHealDenom = 3;
constexpr int kHealAmount = kOwnerMax / kHealDenom;
constexpr int kSustainRounds = 4;
constexpr int kAmpRounds = 2;
constexpr int kAmpPct = 100;
constexpr unsigned kSeed = 1234u;
constexpr State kCast = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr State kAfter = State::BATTLE_FIRST_AFTER_ACTION;
constexpr State kLate = State::BATTLE_SECOND_AFTER_ACTION;
constexpr State kAmpTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture() {
    auto caster = scenario::make_pet(1, "audit caster", {kMove, kBasic, kAccuracyMove, kBasic, kBasic}, 200, 80, kOwnerMax);
    caster.hp() = kInitialHp;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 150, 80, kOwnerMax);
    const auto foe = scenario::make_pet(3, "audit foe", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 80, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

struct Logic { EffectFn sustain; EffectFn amp; };

Logic check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 && skill.must_hit &&
              skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 5 && skill.carryEffects.empty(),
          "retain the full unchanged sure-hit DB carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only core base priority is selected separately");
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit != branches.end() && hit->second.size() == 3,
          "the original 962, 532 and 693 are all native HIT clauses");
    const auto clause = [&](int index, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[index];
        const auto& e = node.effect;
        const auto& args = e.args.owned_int_args;
        CHECK(e.id == id && node.registerState == kCast && e.left_round == 0 &&
                  e.logic && e.logic == EffectFactory::getInstance().getEffect(id).logic &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  args.size() == payload.size() + 2 && std::equal(payload.begin(), payload.end(), args.begin() + 2),
              "retain the registered cast function and exact DB payload for " << id);
        return e.logic;
    };
    clause(0, kBoost, {1});
    return {clause(1, kSustain, {kSustainRounds, kHealDenom}), clause(2, kAmp, {kAmpRounds, kAmpPct})};
}

void check_levels(const BattleContext& ctx, int other, int hit) {
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        const int expected = i == kAbilityLevelIndexHit ? hit : other;
        CHECK_EQ(ctx.ability_levels[kOwner][i], expected, "caster's authoritative level in slot " << i);
        CHECK_EQ(ctx.ws.view_levels[kOwner][i], expected, "caster's level view in slot " << i);
        CHECK_EQ(ctx.ability_levels[kFoe][i], 0, "the foe does not receive 962's boost");
    }
}

const ContinuousEffect* live_tick(const BattleContext& ctx, State timing, int id) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() != id || !node.isRoundEffect() || node.isActionOneShot() ||
            node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!found, "same-source refresh must not duplicate the companion window for " << id);
        found = &node;
    }
    return found;
}

void check_windows(const BattleContext& ctx, int start, Logic logic) {
    const auto check = [&](State timing, int id, int rounds, int value, EffectFn cast) {
        const auto* tick = live_tick(ctx, timing, id);
        CHECK(tick, "the real companion window is active: " << id);
        CHECK(tick->getTriggerState() == timing && tick->owner() == kOwner && tick->source_id_ == id &&
                  tick->scope_ == EffectScope::ON_STAGE && !tick->once_ &&
                  tick->getRegisteredRound() == start && tick->getDurationRounds() == rounds,
              "preserve the companion window's original start, duration and timing");
        const auto& e = *tick->getEffect();
        CHECK((e.logic == cast && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, value}), "retain the companion's audited tick and owned operands");
    };
    check(kAfter, kSustain, kSustainRounds, kHealDenom, logic.sustain);
    check(kLate, kSustain, kSustainRounds, kHealDenom, logic.sustain);
    check(kAmpTiming, kAmp, kAmpRounds, kAmpPct, logic.amp);
}

struct BeforeRound {
    int round;
    int owner_hp;
    int foe_hp;
    std::size_t from;
    explicit BeforeRound(const BattleContext& ctx)
        : round(ctx.roundCount), owner_hp(active(ctx, kOwner).hp()), foe_hp(active(ctx, kFoe).hp()),
          from(ctx.tape_.samples().size()) {}
};

void check_outcome(const BattleContext& ctx, const BeforeRound& before, int skill, int heal, int amp) {
    fresh_decision(ctx);
    int used = 0, heals = 0, pink = 0, red_hits = 0, red = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner) {
                CHECK_EQ(e.skill_id, skill, "the caster executed the selected native skill");
                ++used;
            }
            if (e.type == EventType::EVENT_HEAL_RESTORED) {
                CHECK(e.target == kOwner && e.amount == heal && e.state == static_cast<int>(kAfter),
                      "532 restores actual HP at AFTER_ACTION");
                ++heals;
            }
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            CHECK(e.actor == kOwner && e.target == kFoe, "the foe skips; all damage comes from the caster");
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                ++red_hits;
                red += e.amount;
            } else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE) && e.amount == heal &&
                          e.state == static_cast<int>(kAfter), "532 emits matching percent-tier pink, not red amplification");
                ++pink;
            }
        }
    }
    CHECK_EQ(ctx.roundCount, before.round + 1, "one real FSM round completed");
    CHECK_EQ(used, 1, "one selected caster skill was used");
    CHECK_EQ(heals, heal > 0 ? 1 : 0, "exactly one nonzero 532 heal when eligible");
    CHECK_EQ(pink, heals, "each actual heal gives exactly one equal pink hit");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], heal, "heal ledger records actual gain, including clamping");
    CHECK_EQ(ctx.ws.damage_add_extra_mul[kOwner][0], amp, "the actual 693 input is separate from 532");
    CHECK_EQ(red_hits, skill == kBasic ? 1 : 0, "only the genuine follow-up attack produces red");
    if (skill == kBasic) {
        const int base = ctx.ws.guard_detect_damage[kFoe];
        CHECK(base > 0 && red == base * (100 + amp) / 100, "693 applies its extra multiplier to observed red only");
    }
    CHECK_EQ(active(ctx, kOwner).hp(), before.owner_hp + heal, "caster's HP matches actual restoration");
    CHECK_EQ(active(ctx, kFoe).hp(), before.foe_hp - heal - red, "foe HP reflects the two independent damage channels");
}

Logic first_cast(Source& battle, bool accuracy_only = false) {
    auto& ctx = battle.context();
    const auto logic = check_carrier(ctx.getPet(kOwner).skills[0]);
    check_levels(ctx, 0, 0);
    if (accuracy_only) {
        check_native(ctx.getPet(kOwner).skills[2], 4, {5, 100, 1});
        const BeforeRound setup(ctx);
        submit(battle, kOwner, Action::SelectSkill, 2);
        submit(battle, kFoe, Action::Skip);
        check_outcome(ctx, setup, kAccuracyMove, 0, 0);
        check_levels(ctx, 0, 1);
    }
    const BeforeRound before(ctx);
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    check_outcome(ctx, before, kMove, kHealAmount, 0);
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, 4, "the full carrier spent one PP");
    check_levels(ctx, accuracy_only ? 1 : 2, 2);
    check_windows(ctx, before.round, logic);
    return logic;
}

void test_no_boost() {
    Source accuracy_only(fixture(), kSeed);
    first_cast(accuracy_only, true); // A real +1 Accuracy alone prevents doubling of the other five stages.

    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto logic = first_cast(mother);
    first_cast(direct);
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent same-seed FSM reached the same boosted decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][kAbilityLevelIndexHit], 2,
             "962 clone retained the doubled authoritative Accuracy stage in ability_levels");
    check_levels(replay, 2, 2);
    check_windows(replay, start, logic);
    parked.matches(replay, "clone retained the complete post-cast stage and window state");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kOwner], 1, "only the sibling changed the caster");
    check_levels(swapped, 0, 0);
    CHECK(!live_tick(swapped, kAfter, kSustain) && !live_tick(swapped, kLate, kSustain) &&
              !live_tick(swapped, kAmpTiming, kAmp), "switch invalidated only this branch's companion windows");
    CHECK_EQ(swapped.seerRobot[kOwner].elfPets[0].hp(), active(root, kOwner).hp(), "the benched caster retained its HP");
    parked.matches(root, "switch did not change the parked mother");
    parked.matches(replay, "switch did not change the replay fork");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input never advances independent direct play");
        parked.matches(root, "replay never advances the parked source");
        check_levels(root, 2, 2);
        switched.matches(swapped, "replay never advances the switched sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed direct FSM matches after each input");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "actual heal ledgers agree");
    };
    BeforeRound before(replay);
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::Skip);
    check_outcome(replay, before, kBasic, kHealAmount, kAmpPct);
    check_levels(replay, 2, 2);
    CHECK(!live_tick(replay, kAmpTiming, kAmp), "the original 693 expired before the longer 532");
    CHECK(live_tick(replay, kAfter, kSustain), "the original 532 is still active at the recast decision");

    before = BeforeRound(replay);
    const int capped = kOwnerMax - before.owner_hp;
    CHECK(capped > 0 && capped < kHealAmount, "the recast has a smaller deficit than 532's nominal heal");
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    check_outcome(replay, before, kMove, capped, 0);
    check_levels(replay, 3, 3); // Existing +2 stages make the second real cast add only +1.
    check_levels(direct.context(), 3, 3);
    check_windows(replay, before.round, logic);
    CHECK_EQ(active(replay, kOwner).skills[0].pp, 3, "recast spent another genuine carrier PP");
    CHECK_EQ(replay.roundCount, start + 3, "two full post-clone rounds match direct play");
    fresh_decision(direct.context());
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_no_boost();
}
