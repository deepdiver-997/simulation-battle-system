// Effect 681: DB move 23969, sole [681:2]. The original pair is ID/source
// 681 in two distinct buckets: ROUND_START for crit, FIRST_MOVE_RIGHT for hit.
// Use a native zero-crit sure-hit attack for the crit-only probe, then a
// native 70%-accuracy attack with a would-miss ticket for the accuracy probe.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 23969;
constexpr int kEffect = 681;
constexpr int kRounds = 2;
constexpr int kSure = 10037;
constexpr int kPlain = 11041;
constexpr int kPlainAccuracy = 70;
constexpr State kCritTiming = State::BATTLE_ROUND_START;
constexpr State kHitTiming = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr std::uint64_t kOriginalKey = (static_cast<std::uint64_t>(kEffect) << 32) | kEffect;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove, kSure, kPlain, kSure, kPlain},
                                          200, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kSure, kPlain, kSure, kPlain, kSure},
                                            150, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit foe", {kSure, kPlain, kSure, kPlain, kSure},
                                        100, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

unsigned probe_seed(const std::array<SeerRobot, 2>& robots) {
    // Read from a real legal decision, past setup. The carrier draws nothing.
    // The first two live attacks draw one red variance ticket each; without
    // granted accuracy, the second would use its next draw for the 70% hit gate.
    for (unsigned seed = 1; seed <= 256; ++seed) {
        Source initial(robots, seed);
        auto oracle = initial.context().rng();
        (void)oracle.next();
        const int live_gate = oracle.next() % 100;
        const int expired_gate = oracle.next() % 100;
        if (live_gate >= kPlainAccuracy && expired_gate >= kPlainAccuracy) return seed;
    }
    CHECK(false, "expected natural accuracy tickets that distinguish granted hit from the 70% gate");
    return 0;
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.must_hit && skill.power == 0 &&
              skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 10 && skill.carryEffects.empty(),
          "use the unchanged DB carrier 23969");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only the core priority clause registers at selection");
    const auto& effect = check_native(skill, kEffect, {kRounds});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "681 is the sole native one-shot HIT clause");
    return effect.logic;
}

void check_probes(const BattleContext& ctx) {
    for (int slot : {1, 2}) {
        const auto& skill = pet(ctx, kOwner).skills[slot];
        CHECK(skill.id == (slot == 1 ? kSure : kPlain) && skill.type == SkillType::Physical &&
                  skill.must_hit == (slot == 1) && skill.accuracy == (slot == 1 ? 100 : kPlainAccuracy) &&
                  skill.critical_strike_rate == 0.0f && skill.priority == 0 && skill.effectBranches().empty(),
              "original plain attacks isolate crit and accuracy");
    }
}

const ContinuousEffect* find_tick(const BattleContext& ctx, State timing, bool live_only) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        if (node.getEffectId() != kEffect || node.isActionOneShot()) continue;
        if (live_only && (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner])) continue;
        CHECK(!found && key == kOriginalKey, "the original ID/source 681 key occurs once in this timing bucket");
        found = &node;
    }
    return found;
}

void check_node(const ContinuousEffect& node, State timing, int start, EffectFn cast) {
    CHECK(node.owner() == kOwner && node.getTriggerState() == timing && node.source_id_ == kEffect &&
              node.scope_ == EffectScope::ON_STAGE && !node.once_ && node.getRegisteredRound() == start &&
              node.getDurationRounds() == kRounds && node.isRoundEffect() && !node.isActionOneShot(),
          "both original runtime nodes keep the next-round start, owner, and duration");
    const auto& effect = *node.getEffect();
    CHECK((effect.id == kEffect && EffectFactory::is_clone_audited(effect) && effect.logic == cast && !effect.args.extra &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe}),
          "both ticks retain the two integers and the actual audited factory identity");
    if (timing == kCritTiming) {
        CHECK((effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{2}),
              "ROUND_START identifies crit with a single two-element owned slice");
    } else {
        CHECK((effect.args.owned_vec_offsets == std::vector{0, 1} && effect.args.owned_vec_sizes == std::vector{1, 1}),
              "FIRST_MOVE_RIGHT identifies hit with two one-element owned slices");
    }
}

void check_ticks(const BattleContext& ctx, int start, EffectFn cast) {
    const auto* crit = find_tick(ctx, kCritTiming, true);
    CHECK(crit, "the live 681 ROUND_START crit node survives clone materialization");
    const auto* hit = find_tick(ctx, kHitTiming, true);
    CHECK(hit, "the live 681 FIRST_MOVE_RIGHT hit node survives clone materialization");
    check_node(*crit, kCritTiming, start, cast);
    check_node(*hit, kHitTiming, start, cast);
}

void check_no_ticks(const BattleContext& ctx, bool removed) {
    for (State timing : {kCritTiming, kHitTiming}) {
        CHECK(!find_tick(ctx, timing, !removed), "neither 681 timing can remain active after expiry or switching");
    }
}

void check_display(const Checkpoint& snapshot, int start) {
    const auto& buckets = snapshot.state.at("skillEffects");
    for (State timing : {kCritTiming, kHitTiming}) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p" + std::to_string(kOwner);
        CHECK(buckets.contains(key), "both 681 timings appear in fullstate");
        const auto& entries = buckets.at(key).at("effects");
        CHECK(std::any_of(entries.begin(), entries.end(), [start](const auto& e) {
            return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("registeredRound") == start &&
                   e.at("duration") == kRounds && e.at("isExpired") == false && e.at("invalidated") == false;
        }), "fullstate retains the original ID and timing metadata for this 681 node");
    }
}

void check_cursor(const BattleContext& ctx, const SbsRng& expected) {
    CHECK_EQ(ctx.rng().state(), expected.state(), "the natural hit gate or red variance used the expected RNG position");
    CHECK_EQ(ctx.rng().draw_count(), expected.draw_count(), "681 does not draw extra crit or hit dice while granting certainty");
}

void check_attack(const BattleContext& ctx, std::size_t begin, int foe_hp, int id, bool boosted, bool hit) {
    CHECK_EQ(ctx.ws.must_crit[kOwner], boosted, "ROUND_START rewrote the real crit flag only during the window");
    CHECK_EQ(ctx.ws.must_hit_grant[kOwner], boosted, "MOVE_RIGHT granted hit to this attack only during the window");
    CHECK_EQ(ctx.crit_happened[kOwner], boosted && hit, "the zero-natural-crit attack is only critical when granted");
    CHECK(ctx.ws.skill_exec_result[kOwner] == (hit ? SkillExecResult::HIT : SkillExecResult::SKILL_INVALID),
          "the real skill resolution distinguishes natively landed or dodged attacks");
    const auto events = [&](EventType type) {
        return count_events(ctx, begin, [&](const BattleEvent& e) {
            return e.type == type && e.actor == kOwner && e.target == kFoe &&
                   (type != EventType::EVENT_SKILL_USED || (e.skill_id == id && !e.used_attribute));
        });
    };
    CHECK_EQ(events(EventType::EVENT_SKILL_USED), 1, "one real attack probe was used");
    CHECK_EQ(events(EventType::EVENT_HIT), hit ? 1 : 0, "hit event agrees with the gate");
    CHECK_EQ(events(EventType::EVENT_SKILL_INVALID), hit ? 0 : 1, "only the expired non-must-hit attack misses");
    const int loss = foe_hp - pet(ctx, kFoe).hp();
    CHECK_EQ(loss > 0, hit, "only an actual landed hit reduces foe HP");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) return false;
        CHECK(e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount == loss, "the landed probe dealt real red damage");
        return true;
    }), hit ? 1 : 0, "exactly one red event after a hit, none after a miss");
    if (hit) CHECK_EQ(ctx.resolvedDamage.isCrit, boosted, "the actual red damage snapshot records whether this hit crit");
}

EffectFn cast_window(Source& source) {
    auto& ctx = source.context();
    const auto cast = check_carrier(pet(ctx, kOwner).skills[0]);
    check_probes(ctx);
    const auto oracle = ctx.rng();
    const int round = ctx.roundCount;
    const int pp = pet(ctx, kOwner).skills[0].pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real cast completed before the fork");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "23969 spent its native PP");
    CHECK(!ctx.ws.must_crit[kOwner] && !ctx.ws.must_hit_grant[kOwner], "neither tick retroactively activates on the cast round");
    check_cursor(ctx, oracle);
    check_ticks(ctx, round + 1, cast);
    return cast;
}

void test_window() {
    const auto robots = fixture();
    const unsigned seed = probe_seed(robots);
    Source mother(robots, seed);
    Source direct(robots, seed);
    const auto& root = mother.context();
    const int start = root.roundCount + 1;
    const auto cast = cast_window(mother);
    CHECK(cast_window(direct) == cast, "independent same-seed FSM ran the same native cast");
    const Checkpoint parked(root);
    check_display(parked, start);
    parked.matches(direct.context(), "independent play reached the same two-tick decision");

    // MUT: omit BattleCloneFieldOrdinal::skills_effects only around this fork.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ticks(replay, start, cast);
    parked.matches(replay, "fork retained both live 681 runtime nodes");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling picked the reserve");
    check_no_ticks(switched, true);
    parked.matches(root, "switching did not clear the mother's ticks");
    parked.matches(replay, "switching did not clear the replay fork's ticks");
    const Checkpoint sibling_parked(switched);
    const auto mother_draws = root.rng().draw_count();

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not advance the mother");
        CHECK_EQ(root.rng().draw_count(), mother_draws, "the replay never consumed the mother's RNG");
        sibling_parked.matches(switched, "the switched sibling stayed independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same seed and real FSM inputs agree after each submission");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "RNG draw counts agree as well as state");
    };
    const auto follow = [&](int slot, bool boosted, bool hit) {
        const auto begin = replay.tape_.samples().size();
        const int foe_hp = pet(replay, kFoe).hp();
        const int round = replay.roundCount;
        auto oracle = replay.rng();
        const int ticket = oracle.next() % 100;
        if (slot == 2) CHECK(ticket >= kPlainAccuracy, "the pending natural accuracy ticket would miss at base accuracy");
        // All four probes consume one draw: hit -> red variance; natural miss -> accuracy only.
        both(kOwner, Action::SelectSkill, slot);
        both(kFoe, Action::Skip);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, round + 1, "the attack probe completed a real replay round");
        check_attack(replay, begin, foe_hp, slot == 1 ? kSure : kPlain, boosted, hit);
        check_cursor(replay, oracle);
    };

    follow(1, true, true); // Isolate forced crit on an innately sure-hit attack.
    check_ticks(replay, start, cast);
    follow(2, true, true); // Isolate granted hit: the unchanged plain attack would miss.
    CHECK_EQ(replay.roundCount, start + kRounds, "both next-round ticks reached their original expiry");
    check_no_ticks(replay, false);
    follow(2, false, false); // Same native 70% attack, now the real hit gate misses.
    check_no_ticks(replay, true);
    follow(1, false, true);  // Innately sure-hit again, now no automatic crit.
    check_ticks(root, start, cast);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
