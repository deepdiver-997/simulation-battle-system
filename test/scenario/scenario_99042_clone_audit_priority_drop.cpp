// Effect 619: unchanged DB move 34497, sole [619:1,1], 95% non-sure-hit.
// burn_trio_skills.cpp registers the caster's MOVE_RIGHT node for [R+1,R+2).
// It subtracts one from the opposing side before priority comparison, rather
// than raising the caster's priority or changing the casting round's order.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 619;
constexpr int kMove = 34497;
constexpr int kFollow = 20010;
constexpr int kBasic = 10037;
constexpr int kAccuracy = 95;
constexpr int kRounds = 1;
constexpr int kDrop = 1;
constexpr unsigned kSeed = 1234u;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kFollow, kBasic, kBasic, kBasic}, 100, 80, 1600);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kFollow, kBasic, kBasic, kBasic, kBasic}, 90, 80, 1600);
    const auto foe = scenario::make_pet(3, "audit foe", {kFollow, kBasic, kBasic, kBasic, kBasic}, 250, 80, 2200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.power == 120 &&
              skill.accuracy == kAccuracy && !skill.must_hit && skill.priority == 0 && skill.maxPP == 10,
          "use the full and unchanged DB attack, including its real accuracy");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == kTiming &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "the 619 cast is not itself a selection hook");
    const auto& effect = check_native(skill, kEffect, {kRounds, kDrop});
    CHECK((skill.effectBranches().size() == 1 && effect.left_round == 0 &&
           skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT &&
           effect.logic == EffectFactory::getInstance().getEffect(kEffect).logic &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe, kRounds, kDrop} &&
           effect.args.owned_vec_offsets.empty() && effect.args.owned_vec_sizes.empty()),
          "the normal cast uses the untagged original [owner,target,1,1] payload");
    return effect.logic;
}

const ContinuousEffect* find_tick(const BattleContext& ctx, int side, bool live_only = true) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, side)) {
        (void)key;
        if (node.getEffectId() != kEffect || !node.isRoundEffect() || node.isActionOneShot()) continue;
        if (live_only && (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[side])) continue;
        CHECK(!found, "only one 619 tick in the owner's MOVE_RIGHT bucket");
        found = &node;
    }
    return found;
}

void check_tick(const BattleContext& ctx, const ContinuousEffect& tick, int cast_round, EffectFn cast) {
    const int start = cast_round + 1;
    CHECK(tick.owner() == kOwner && tick.getTriggerState() == kTiming && tick.source_id_ == kEffect &&
              tick.scope_ == EffectScope::ON_STAGE && !tick.once_ && tick.getRegisteredRound() == start &&
              tick.getDurationRounds() == kRounds && tick.valid_id_ == ctx.round_effect_valid_id[kOwner],
          "619 keeps the caster-owned window starting next round, even on a second-moving cast");
    CHECK(!find_tick(ctx, kFoe, false), "no 619 tick is registered on the affected side's bucket");
    const auto& e = *tick.getEffect();
    CHECK((e.logic == cast && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kDrop, start, start + kRounds} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{4}),
          "619 shares its audited cast identity, using the exact tagged [owner,down,start,expire] tick payload");
}

void check_order(const BattleContext& ctx, std::size_t from, int first, int owner_move, int foe_move) {
    CHECK_EQ(ctx.ws.preemptive_right, first == kOwner ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2,
             "MOVE_RIGHT chose the expected first mover");
    std::vector<std::pair<int, int>> seen;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_USED) seen.emplace_back(e.actor, e.skill_id);
        }
    }
    const std::pair<int, int> owner{kOwner, owner_move};
    const std::pair<int, int> foe{kFoe, foe_move};
    CHECK((seen == (first == kOwner ? std::vector{owner, foe} : std::vector{foe, owner})),
          "the genuine skills executed in the same order that MOVE_RIGHT selected");
}

EffectFn cast_window(Source& battle) {
    auto& ctx = battle.context();
    const auto cast = check_carrier(ctx.getPet(kOwner).skills[0]);
    check_native(ctx.getPet(kOwner).skills[1], 4, {0, 100, 2});
    check_native(ctx.getPet(kFoe).skills[0], 4, {0, 100, 2});
    const int cast_round = ctx.roundCount;
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int foe_hp = ctx.getPet(kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    auto oracle = ctx.rng();
    CHECK(oracle.next() % 100 < kAccuracy, "the 95% original carrier lands on its real seeded roll");
    (void)oracle.next(); // One normal red-damage variance draw after the native HIT clause.
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, cast_round + 1, "both genuine skills completed the casting round");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the original attack spent one PP");
    CHECK(ctx.getPet(kFoe).hp() < foe_hp, "the real attack landed red damage");
    CHECK(ctx.rng().state() == oracle.state() && ctx.rng().draw_count() == oracle.draw_count(),
          "actual accuracy and red variance ran without any additional 619 draw");
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], 0, "619 did not raise the caster's priority");
    CHECK_EQ(ctx.ws.preemptive_level[kFoe], 0, "619 did not lower priority on its own casting round");
    check_order(ctx, from, kFoe, kMove, kFollow);
    const auto* tick = find_tick(ctx, kOwner);
    CHECK(tick, "the successful DB HIT installed 619 for the next decision");
    check_tick(ctx, *tick, cast_round, cast);
    return cast;
}

void test_priority_drop() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto cast = cast_window(mother);
    CHECK(cast_window(direct) == cast, "independent same-seed cast used the same native function");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct FSM reached the same next-round window");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto* tick = find_tick(replay, kOwner);
    CHECK(tick, "619 clone retained the live opponent-priority node in skills_effects");
    check_tick(replay, *tick, start, cast);
    const Checkpoint cloned(replay);
    const auto key = std::to_string(static_cast<int>(kTiming)) + "_p0";
    const auto& entries = cloned.state.at("skillEffects").at(key).at("effects");
    CHECK(std::any_of(entries.begin(), entries.end(), [start](const auto& e) {
        return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("isExpired") == false &&
               e.at("invalidated") == false && e.at("registeredRound") == start + 1 && e.at("duration") == kRounds;
    }), "fullstate exposes the caster-owned live next-round 619 node");
    parked.matches(replay, "the fork retains the real post-cast decision");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kOwner], 1, "only the sibling switched the caster out");
    CHECK_EQ(swapped.ws.preemptive_level[kFoe], 0, "switching invalidates the drop even on the round it would apply");
    CHECK(!find_tick(swapped, kOwner, false), "cleanup removed the old caster's stage window in the sibling");
    parked.matches(root, "switching the sibling did not invalidate the mother's node");
    parked.matches(replay, "switching the sibling did not invalidate the replay fork's node");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, int slot) {
        const Checkpoint before(direct.context());
        submit(*fork, side, Action::SelectSkill, slot);
        before.matches(direct.context(), "fork input cannot advance the direct battle");
        parked.matches(root, "the source remains parked with the live 619 window");
        switched.matches(swapped, "replay cannot advance the switched sibling");
        submit(direct, side, Action::SelectSkill, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed direct FSM agrees after every input");
        for (int s = 0; s < 2; ++s) {
            CHECK_EQ(replay.ws.preemptive_level[s], direct.context().ws.preemptive_level[s], "priority workspace agrees in both battles");
        }
    };
    for (int offset = 1; offset <= kRounds + 1; ++offset) {
        const bool live = offset <= kRounds;
        const auto from = replay.tape_.samples().size();
        CHECK_EQ(replay.roundCount, start + offset, "probe the original next-round window and its exact expiry");
        CHECK_EQ(find_tick(replay, kOwner) != nullptr, live, "only R+1 has the live MOVE_RIGHT tick");
        both(kOwner, 1);
        both(kFoe, 0);
        fresh_decision(replay);
        fresh_decision(direct.context());
        CHECK_EQ(replay.ws.preemptive_level[kOwner], 0, "caster's zero base priority is unchanged");
        CHECK_EQ(replay.ws.preemptive_level[kFoe], live ? -kDrop : 0, "only the foe's priority drops during the window");
        check_order(replay, from, live ? kOwner : kFoe, kFollow, kFollow);
    }
    CHECK_EQ(replay.roundCount, start + 3, "two full replay rounds crossed the original expiry");
    CHECK(!find_tick(replay, kOwner, false), "cleanup removed the expired 619 node");
    CHECK_EQ(active(replay, kOwner).skills[0].pp, 9, "neither replay round recast the window");
    CHECK(find_tick(root, kOwner), "neither switch nor natural expiry reached the parked source");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_priority_drop();
}
