// Effect 440: DB move 26174, sole [440] / [3,2]. batch_b_skills.cpp
// immediately writes the foe's multiplier; real PP is paid at that mover's
// AFTER_ACTION. First-moving casts can double that same payment; second-moving
// casts cannot retroactively change it and register the full window from R+1.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

#include <optional>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 26174;
constexpr int kAttack = 10037;
constexpr int kLowPpAttack = 10162;
constexpr int kEffect = 440;
constexpr int kRounds = 3;
constexpr int kMultiplier = 2;
constexpr int kNormalCost = 1;
constexpr unsigned kSeed = 1234u;
constexpr State kTick = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture(bool owner_first) {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack},
                                          owner_first ? 200 : 120, 100, 3000);
    auto foe = scenario::make_pet(2, "audit foe", {kAttack, kLowPpAttack, kAttack, kAttack, kAttack},
                                  owner_first ? 120 : 200, 100, 3000);
    foe.skills[1].pp = 1; // Starting balance in a distinct real slot; no mid-battle PP writes.
    const auto reserve = scenario::make_pet(3, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                            160, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && !skill.must_hit && skill.accuracy == 100 &&
              skill.priority == 0 && skill.power == 0 && skill.maxPP == 10 && skill.carryEffects.empty(),
          "use the unchanged DB carrier with its natural hit roll");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is registered at selection");
    const auto& effect = check_native(skill, kEffect, {kRounds, kMultiplier});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the sole 440 clause executes from its ordinary HIT timing");
    return effect.logic;
}

void check_multiplier(const BattleContext& ctx, int expected) {
    CHECK_EQ(ctx.ws.skill_pp_cost_multiplier[kOwner], kNormalCost, "440 did not change its caster's cost");
    CHECK_EQ(ctx.ws.skill_pp_cost_multiplier[kFoe], expected, "the foe's actual PP multiplier for the completed round");
}

enum class Window { Live, Inactive, Removed };

void check_tick(const BattleContext& ctx, int start, EffectFn cast, Window expected) {
    int live = 0;
    for (const auto& [key, node] : ctx.skills_effects.at(kTick, kOwner)) {
        (void)key;
        if (node.getEffectId() != kEffect) continue;
        CHECK(expected != Window::Removed, "440 ROUND_START node should be gone after cleanup");
        if (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        ++live;
        CHECK(node.isRoundEffect() && !node.isActionOneShot() && !node.once_ && node.owner() == kOwner &&
                  node.source_id_ == kEffect && node.getTriggerState() == kTick && node.scope_ == EffectScope::ON_STAGE &&
                  node.getRegisteredRound() == start && node.getDurationRounds() == kRounds,
              "440 preserves the action-order-dependent original lifetime and caster binding");
        const auto& effect = *node.getEffect();
        CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
               effect.args.owned_int_args == std::vector{kOwner, kFoe, kRounds, kMultiplier} &&
               effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{4}),
              "440's four-int tick keeps its original operands and owned tag, distinct from the cast despite equal arity");
    }
    CHECK_EQ(live, expected == Window::Live ? 1 : 0, "live 440 ROUND_START node in skills_effects");
}

void check_display(const Checkpoint& snapshot, int start) {
    const auto key = std::to_string(static_cast<int>(kTick)) + "_p" + std::to_string(kOwner);
    const auto& buckets = snapshot.state.at("skillEffects");
    CHECK(buckets.contains(key), "fullstate contains the owner's 440 timing");
    const auto& entries = buckets.at(key).at("effects");
    CHECK(std::any_of(entries.begin(), entries.end(), [start](const auto& e) {
        return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("registeredRound") == start &&
               e.at("duration") == kRounds && e.at("isExpired") == false && e.at("invalidated") == false;
    }), "fullstate shows the live 440 node with its original window metadata");
}

struct PaymentProbe {
    std::size_t begin;
    int owner_hp;
    std::array<int, 2> before_pp;

    explicit PaymentProbe(const BattleContext& ctx)
        : begin(ctx.tape_.samples().size()), owner_hp(pet(ctx, kOwner).hp()),
          before_pp{pet(ctx, kFoe).skills[0].pp, pet(ctx, kFoe).skills[1].pp} {}
};

void check_payment(const BattleContext& ctx, PaymentProbe before, int slot, int cost,
                   std::optional<State> timing = std::nullopt) {
    const int id = slot == 0 ? kAttack : kLowPpAttack;
    const auto& attacked_with = pet(ctx, kFoe).skills[slot];
    CHECK_EQ(attacked_with.id, id, "the expected native skill occupies the payment slot");
    CHECK_EQ(count_events(ctx, before.begin, [id](const BattleEvent& event) {
        return event.type == EventType::EVENT_SKILL_USED && event.actor == kFoe && event.target == kOwner &&
               event.skill_id == id && !event.used_attribute;
    }), 1, "the foe actually used the probe rather than failing selection");
    const int red = before.owner_hp - pet(ctx, kOwner).hp();
    CHECK(red > 0, "the selected probe landed even with only one PP remaining");
    CHECK_EQ(count_events(ctx, before.begin, [&](const BattleEvent& event) {
        return event.type == EventType::EVENT_TAKE_DAMAGE && event.actor == kFoe && event.target == kOwner &&
               event.damage_kind == static_cast<int>(DamageKind::NORMAL) && event.amount == red &&
               (!timing || event.state == static_cast<int>(*timing));
    }), 1, "the real red event proves the attack and, on cast, its execution order");
    CHECK_EQ(count_events(ctx, before.begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_PP_REDUCED;
    }), 0, "ordinary or multiplied skill payment is not a separate PP-drain effect");
    CHECK(ctx.ws.skill_pp_cost_consumed[kFoe], "the foe reached the real AFTER_ACTION consumption point");
    CHECK_EQ(attacked_with.pp, before.before_pp[slot] - cost, "the actual payment debited exactly the expected PP");
    CHECK(attacked_with.pp >= 0, "low balances never go negative or become the unlimited sentinel");
    CHECK_EQ(pet(ctx, kFoe).skills[1 - slot].pp, before.before_pp[1 - slot], "the unselected slot kept its balance");
}

EffectFn cast_window(Source& battle, bool owner_first) {
    auto& ctx = battle.context();
    const auto cast = check_carrier(pet(ctx, kOwner).skills[0]);
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const int round = ctx.roundCount;
    const PaymentProbe before(ctx);
    check_multiplier(ctx, kNormalCost);
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the cast completed a real round");
    CHECK(ctx.ws.preemptive_right == (owner_first ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
          "the fixture exercises its intended action order");
    CHECK_EQ(count_events(ctx, before.begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_HIT && event.actor == kOwner && event.target == kFoe;
    }), 1, "the original 100-accuracy carrier hit");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - kNormalCost, "the carrier itself paid normal PP");
    check_multiplier(ctx, kMultiplier); // Written even when the foe already paid in FIRST_AFTER_ACTION.
    check_payment(ctx, before, 0, owner_first ? kMultiplier : kNormalCost,
                  owner_first ? State::BATTLE_SECOND_ATTACK_DAMAGE : State::BATTLE_FIRST_ATTACK_DAMAGE);
    check_tick(ctx, round + (owner_first ? 0 : 1), cast, Window::Live);
    return cast;
}

void test_cost_window(bool owner_first) {
    Source mother(fixture(owner_first), kSeed);
    Source direct(fixture(owner_first), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount + (owner_first ? 0 : 1);
    const int expiry = start + kRounds;
    const auto cast = cast_window(mother, owner_first);
    CHECK(cast_window(direct, owner_first) == cast, "the independent cast used the same native 440 effect");
    const Checkpoint parked(root);
    check_display(parked, start);
    parked.matches(direct.context(), "same-seed independent play reached the live 440 decision");

    // MUT: skip BattleCloneFieldOrdinal::skills_effects at this materialization.
    // check_tick fails on the missing live node before generic comparison.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, cast, Window::Live);
    check_multiplier(replay, kMultiplier);
    parked.matches(replay, "post-cast fork preserved the scoped 440 tick and payment state");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling switched to its reserve");
    check_tick(switched, start, cast, Window::Removed);
    // A ROUND_START write can precede the ordinary switch; probe the next
    // reset while this round would still be inside the original window.
    CHECK(switched.roundCount < expiry, "the switched comparison is before natural expiry");
    const PaymentProbe switched_probe(switched);
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(switched);
    check_multiplier(switched, kNormalCost);
    check_payment(switched, switched_probe, 0, kNormalCost);
    parked.matches(root, "sibling switching and payment did not reach the mother");
    parked.matches(replay, "sibling switching and payment did not reach replay");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not change the mother's payment or window");
        check_multiplier(root, kMultiplier);
        sibling_parked.matches(switched, "the divergent sibling stayed at its own decision");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same seed and input agree after each submission");
        CHECK_EQ(replay.ws.skill_pp_cost_multiplier[kFoe], direct.context().ws.skill_pp_cost_multiplier[kFoe],
                 "both paths used the same cost multiplier");
    };
    const int clone_round = replay.roundCount;
    const int carrier_pp = pet(replay, kOwner).skills[0].pp;
    for (int round = clone_round; round <= expiry; ++round) {
        const bool active = round < expiry;
        const int slot = round == clone_round + 1 ? 1 : 0;
        const PaymentProbe before(replay);
        if (slot == 1) {
            CHECK(active, "the low-PP attack must actually run under the doubled cost");
            CHECK_EQ(before.before_pp[slot], 1, "the alternate skill starts this probe with one PP");
        }
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill, slot);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, round + 1, "both FSMs completed one more round");
        check_multiplier(replay, active ? kMultiplier : kNormalCost);
        const int paid = active && slot == 0 ? kMultiplier : kNormalCost;
        check_payment(replay, before, slot, paid);
        if (slot == 1) {
            CHECK(pet(replay, kFoe).skills[slot].query_selectable(&replay, kFoe) == SkillSelectionResult::PP_EMPTY,
                  "one PP became exactly zero and is no longer selectable");
        }
        CHECK_EQ(pet(replay, kOwner).skills[0].pp, carrier_pp, "owner never recast to refresh the window");
        check_tick(replay, start, cast, !active ? Window::Removed :
                                        replay.roundCount < expiry ? Window::Live : Window::Inactive);
    }
    CHECK(replay.roundCount >= clone_round + 3, "both action-order cases replay multiple rounds and cross expiry");
    check_tick(root, start, cast, Window::Live);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_cost_window(false);
    test_cost_window(true);
}
