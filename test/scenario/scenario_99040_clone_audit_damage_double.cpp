// Effect 776: DB move 26090 carries only [776] with [2]. Audit the current
// implementation, not a NextRounds correction: there is no DB override.
// ROUND_START has passed on the cast round. A first-moving cast registers
// at R (only R+1 can tick); a second-moving cast registers at R+1 (R+1/R+2
// can tick). 776 adds +100 in ordinary AMP, not a factor in AMP_EXTRA.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 776;
constexpr int kMove = 26090;
constexpr int kAttack = 10037;
constexpr int kRounds = 2;
constexpr int kAmpPct = 100;
constexpr State kTiming = State::BATTLE_ROUND_START;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture(bool early) {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack},
                                           early ? 300 : 100, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                            150, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit foe", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                        200, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && !skill.must_hit && skill.accuracy == 100 &&
              skill.power == 0 && skill.priority == 0 && skill.maxPP == 10 && skill.carryEffects.empty(),
          "use the entire unmodified DB carrier 26090");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority registers at selection");
    const auto& effect = check_native(skill, kEffect, {kRounds});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "776 is the sole native one-shot cast clause");
    return effect.logic;
}

const ContinuousEffect* find_tick(const BattleContext& ctx, bool live_only) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        (void)key;
        if (node.getEffectId() != kEffect) continue;
        if (live_only && (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner])) continue;
        CHECK(!found, "only one 776 ROUND_START tick for the caster");
        found = &node;
    }
    return found;
}

void check_tick(const BattleContext& ctx, int start, EffectFn cast) {
    const auto* node = find_tick(ctx, true);
    CHECK(node, "the live 776 ROUND_START node survives clone materialization");
    CHECK(node->owner() == kOwner && node->getTriggerState() == kTiming && node->source_id_ == kEffect &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->getRegisteredRound() == start &&
              node->getDurationRounds() == kRounds && node->isRoundEffect() && !node->isActionOneShot(),
          "776 keeps its original order-dependent start, duration and scope");
    const auto& effect = *node->getEffect();
    CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe, kAmpPct} &&
           effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{3}),
          "the tick has the registered cast identity and the owned three-int AMP payload");
}

void check_display(const Checkpoint& snapshot, int start) {
    const auto key = std::to_string(static_cast<int>(kTiming)) + "_p" + std::to_string(kOwner);
    const auto& buckets = snapshot.state.at("skillEffects");
    CHECK(buckets.contains(key), "fullstate shows the owner's ROUND_START bucket");
    const auto& entries = buckets.at(key).at("effects");
    CHECK(std::any_of(entries.begin(), entries.end(), [start](const auto& event) {
        return event.at("effectId") == kEffect && event.at("sourceId") == kEffect &&
               event.at("registeredRound") == start && event.at("duration") == kRounds &&
               event.at("isExpired") == false && event.at("invalidated") == false;
    }), "fullstate exposes the live 776 tick and original window");
}

void check_amp_inputs(const BattleContext& ctx, int pct) {
    CHECK(ctx.ws.damage_add_pct[kOwner] == static_cast<float>(pct), "776 writes ordinary AMP: " << pct);
    CHECK(ctx.ws.damage_add_pct[kFoe] == 0.0f, "776 never boosts the opponent");
    for (const auto& side : ctx.ws.damage_add_extra_mul) {
        for (const auto value : side) CHECK_EQ(value, 0, "776 does not write any AMP_EXTRA slot");
    }
}

void check_red(const BattleContext& ctx, std::size_t begin, int foe_hp, bool boosted) {
    const auto& damage = ctx.resolvedDamage;
    const int base = ctx.ws.guard_detect_damage[kFoe];
    CHECK(ctx.ws.guard_detect_happened[kFoe] && base > 0 && damage.isRed &&
              damage.attackerId == kOwner && damage.defenderId == kFoe,
          "the chain-head detector sampled the actual pre-AMP red hit");
    CHECK_EQ(ctx.ws.raw_attack_damage[kOwner], base, "native pre-pipeline red ledger agrees with the detector");
    const int pct = boosted ? kAmpPct : 0;
    const int landed = boosted ? 2 * base : base;
    check_amp_inputs(ctx, pct);
    CHECK_EQ(damage.addPct, pct, "the red snapshot attributes the increase to ordinary AMP");
    CHECK_EQ(damage.final, landed, "the native pipeline doubles red only during the 776 window");
    CHECK_EQ(foe_hp - pet(ctx, kFoe).hp(), landed, "actual foe HP loss equals final red damage");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& event) {
        if (event.type != EventType::EVENT_TAKE_DAMAGE || event.actor != kOwner || event.target != kFoe) return false;
        CHECK_EQ(event.damage_kind, static_cast<int>(DamageKind::NORMAL), "ordinary attack damage, not an extra segment");
        CHECK_EQ(event.amount, landed, "the red event records the exact landed amount");
        return true;
    }), 1, "each follow-up cast has exactly one red damage event");
}

EffectFn cast_window(Source& battle, bool early) {
    auto& ctx = battle.context();
    const auto cast = check_carrier(pet(ctx, kOwner).skills[0]);
    const int round = ctx.roundCount;
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const int foe_hp = pet(ctx, kFoe).hp();
    const auto begin = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the casting round completed before forking");
    CHECK(ctx.ws.preemptive_right == (early ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
          "the fixture exercised the intended cast order");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_HIT && event.actor == kOwner && event.target == kFoe;
    }), 1, "the real 26090 cast hit");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "the original cast spent one PP");
    CHECK_EQ(pet(ctx, kFoe).hp(), foe_hp, "the attribute carrier itself dealt no damage");
    check_amp_inputs(ctx, 0); // No immediate write in either cast order.
    check_tick(ctx, round + (early ? 0 : 1), cast);
    return cast;
}

void test_window(bool early) {
    Source mother(fixture(early), kSeed);
    Source direct(fixture(early), kSeed);
    const auto& root = mother.context();
    const int cast_round = root.roundCount;
    const int start = cast_round + (early ? 0 : 1);
    const int boosted_rounds = early ? 1 : 2;
    const auto cast = cast_window(mother, early);
    CHECK(cast_window(direct, early) == cast, "the independent same-seed FSM ran the identical native cast");
    const Checkpoint parked(root);
    check_display(parked, start);
    parked.matches(direct.context(), "independent play reached the same live 776 decision");

    // MUT: bracket only the next line with
    // battle_clone_test_set_materialize_skip(static_cast<int>(BattleCloneFieldOrdinal::skills_effects));
    // and battle_clone_test_set_materialize_skip(-1); the following CHECK(node, ...) must fail.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, cast);
    parked.matches(replay, "post-cast fork retained the live 776 tick");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the divergent sibling switched to the reserve");
    CHECK(!find_tick(switched, false), "switching clears the sibling's on-stage 776 at cleanup");
    parked.matches(root, "sibling switch did not advance the mother");
    parked.matches(replay, "sibling switch did not clear the replay fork's window");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not change the mother");
        sibling_parked.matches(switched, "fork input did not advance the divergent sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed independent FSM agrees after each input");
        CHECK(direct.context().ws.damage_add_pct[kOwner] == replay.ws.damage_add_pct[kOwner], "ordinary AMP inputs agree");
    };
    const int carrier_pp = pet(replay, kOwner).skills[0].pp;
    const int attack_pp = pet(replay, kOwner).skills[1].pp;
    for (int offset = 1; offset <= kRounds + 1; ++offset) {
        CHECK_EQ(replay.roundCount, cast_round + offset, "one complete round per pair of actions");
        const bool boosted = offset <= boosted_rounds;
        if (boosted) check_tick(replay, start, cast);
        else CHECK(!find_tick(replay, true), "no live tick from the original expiry boundary onward");
        const auto begin = replay.tape_.samples().size();
        const int foe_hp = pet(replay, kFoe).hp();
        both(kOwner, Action::SelectSkill, 1);
        both(kFoe, Action::Skip);
        fresh_decision(replay);
        check_red(replay, begin, foe_hp, boosted);
        CHECK_EQ(pet(replay, kOwner).skills[1].pp, attack_pp - offset, "each actual red attack paid one PP");
        CHECK_EQ(pet(replay, kOwner).skills[0].pp, carrier_pp, "no recast refreshed the original window");
        if (!boosted) CHECK(!find_tick(replay, false), "the expired node is physically absent after cleanup");
    }
    CHECK_EQ(replay.roundCount, cast_round + kRounds + 2, "three real follow-up rounds crossed expiry in each order");
    check_amp_inputs(root, 0);
    check_tick(root, start, cast);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window(true);
    test_window(false);
}
