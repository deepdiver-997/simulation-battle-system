// Effect 433: DB move 24622 carries only [433] with [3,0,0,1,0,1,0].
// encarlos_skills.cpp uses 585's stat order: Special Attack and Speed +1.
// The cast gives the first increment immediately; the original window starts
// next round and contributes exactly two ROUND_START increments, then expires.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 24622;
constexpr int kEffect = 433;
constexpr int kAttack = 10037;
constexpr int kRounds = 3;
constexpr int kDuration = kRounds - 1;
constexpr State kCast = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr State kTick = State::BATTLE_ROUND_START;
constexpr unsigned kSeed = 1234u;
constexpr std::array<int, BattleContext::kAbilityLevelSlotCount> kDelta{0, 1, 0, 0, 1, 0};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack},
                                          200, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                            160, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit opponent", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                        120, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.must_hit &&
              skill.power == 0 && skill.priority == 0 && skill.maxPP == 10 && skill.carryEffects.empty(),
          "use the unchanged DB move 24622");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is registered at selection");
    const auto& branches = skill.effectBranches();
    const auto& cast = check_native(skill, kEffect, {kRounds, 0, 0, 1, 0, 1, 0});
    CHECK(branches.size() == 1 && branches.at(SkillExecResult::HIT).front().registerState == kCast &&
              cast.left_round == 0, "the sole DB clause is an immediate skill-effect cast");
    return cast.logic;
}

void check_levels(const BattleContext& ctx, int pulses) {
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat], pulses * kDelta[stat], "caster stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kOwner][stat], pulses * kDelta[stat], "caster stage view in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kFoe][stat], 0, "433 did not change the foe's stages");
        CHECK_EQ(ctx.ws.view_levels[kFoe][stat], 0, "433 did not change the foe's stage view");
    }
}

void check_pulse(const BattleContext& ctx, std::size_t begin, int total, bool lands, State timing) {
    std::array<int, BattleContext::kAbilityLevelSlotCount> seen{};
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type != EventType::EVENT_STAT_CHANGED) continue;
            CHECK(event.target == kOwner && event.stat_index >= 0 && event.stat_index < BattleContext::kAbilityLevelSlotCount,
                  "only the caster's valid slots can receive the 433 increment");
            const int stat = event.stat_index;
            CHECK(lands && kDelta[stat] == 1, "433 cannot change another slot or fire after expiry");
            CHECK_EQ(event.state, static_cast<int>(timing), "the pulse occurred at the immediate cast or exact ROUND_START");
            CHECK_EQ(event.level_delta, 1, "each pulse grants one level, not the accumulated total");
            CHECK_EQ(event.level_after, total, "both affected slots reached the expected new level");
            ++seen[stat];
        }
    }
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        CHECK_EQ(seen[stat], lands ? kDelta[stat] : 0, "one event per affected slot, no extra pulses");
    }
    check_levels(ctx, total);
}

enum class Window { Live, Inactive, Removed };

void check_tick(const BattleContext& ctx, int start, EffectFn cast, Window expected) {
    int live = 0;
    for (const auto& [key, node] : ctx.skills_effects.at(kTick, kOwner)) {
        (void)key;
        if (node.getEffectId() != kEffect) continue;
        CHECK(expected != Window::Removed, "433 ROUND_START node must be gone after cleanup");
        if (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        ++live;
        CHECK(node.isRoundEffect() && !node.isActionOneShot() && !node.once_ && node.owner() == kOwner &&
                  node.source_id_ == kEffect && node.getTriggerState() == kTick && node.scope_ == EffectScope::ON_STAGE &&
                  node.getRegisteredRound() == start && node.getDurationRounds() == kDuration,
              "433 keeps the original start at cast round + 1 and its two-round duration");
        const auto& effect = *node.getEffect();
        CHECK((EffectFactory::is_clone_audited(effect) && effect.logic == cast && !effect.args.extra &&
               effect.args.owned_int_args == std::vector{kOwner, kFoe, 0, 0, 1, 0, 1, 0} &&
               effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{8}),
              "433 preserves all eight tick operands in an owned slice and uses the audited cast function");
    }
    CHECK_EQ(live, expected == Window::Live ? 1 : 0, "live 433 ROUND_START node in skills_effects");
}

void check_display(const Checkpoint& snapshot, int start) {
    const auto key = std::to_string(static_cast<int>(kTick)) + "_p" + std::to_string(kOwner);
    const auto& buckets = snapshot.state.at("skillEffects");
    CHECK(buckets.contains(key), "fullstate contains the owner's ROUND_START bucket");
    const auto& entries = buckets.at(key).at("effects");
    CHECK(std::any_of(entries.begin(), entries.end(), [start](const auto& e) {
        return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("registeredRound") == start &&
               e.at("duration") == kDuration && e.at("isExpired") == false && e.at("invalidated") == false;
    }), "fullstate exposes the live 433 window and its original lifetime");
}

EffectFn cast_window(Source& battle) {
    auto& ctx = battle.context();
    const auto cast = check_carrier(ctx.getPet(kOwner).skills[0]);
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int round = ctx.roundCount;
    const auto begin = ctx.tape_.samples().size();
    check_levels(ctx, 0);
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "cast completed exactly one round");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "24622 spent one PP");
    check_pulse(ctx, begin, 1, true, kCast);
    check_tick(ctx, round + 1, cast, Window::Live);
    return cast;
}

void test_window() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount + 1;
    const auto cast = cast_window(mother);
    CHECK(cast_window(direct) == cast, "the independent FSM ran the same native effect");
    const Checkpoint parked(root);
    check_display(parked, start);
    parked.matches(direct.context(), "direct play reached the same post-cast decision");

    // MUT: skip BattleCloneFieldOrdinal::skills_effects on this materialization.
    // The live ROUND_START count below fails before generic checkpoint comparison.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, cast, Window::Live);
    check_levels(replay, 1);
    parked.matches(replay, "fork inherited the source's immediate stages and next two pulses");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling moved to its reserve");
    check_levels(switched, 0); // ROUND_START may tick before the switch; the reserve must not inherit it.
    check_tick(switched, start, cast, Window::Removed);
    parked.matches(root, "switching in the sibling did not clear the mother's window");
    parked.matches(replay, "switching in the sibling did not clear the replay window");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input left the mother at its live decision");
        sibling_parked.matches(switched, "fork input did not advance the switched sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed battle agrees after each input");
    };
    const int pp = replay.seerRobot[kOwner].elfPets[0].skills[0].pp;
    for (int offset = 0; offset <= kDuration; ++offset) {
        const auto begin = replay.tape_.samples().size();
        // The first tick still fires when the owner skips. The middle round
        // uses a non-carrier attack, so no follow-up tick can be a recast.
        const bool owner_attacks = offset == 1;
        both(kOwner, owner_attacks ? Action::SelectSkill : Action::Skip, owner_attacks ? 1 : 0);
        both(kFoe, owner_attacks ? Action::Skip : Action::SelectSkill);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, start + offset + 1, "one full replay round per action pair");
        const bool live_round = offset < kDuration;
        check_pulse(replay, begin, live_round ? offset + 2 : kRounds, live_round, kTick);
        check_tick(replay, start, cast, offset == 0 ? Window::Live :
                                        live_round ? Window::Inactive : Window::Removed);
        CHECK_EQ(replay.seerRobot[kOwner].elfPets[0].skills[0].pp, pp, "the carrier was not recast");
    }
    check_levels(root, 1);
    check_tick(root, start, cast, Window::Live);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
