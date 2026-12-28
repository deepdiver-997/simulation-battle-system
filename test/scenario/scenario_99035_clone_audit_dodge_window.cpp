// Effect 426: DB move 27017, sole [426] / [2,50], 96 accuracy (not must-hit).
// In round_window.cpp the first-moving cast immediately writes 0.5 dodge;
// the next ROUND_START restores it after workspace reset. Use an unchanged
// 100-accuracy non-must-hit attack to prove the actual 100 -> 50 hit gate.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 27017;
constexpr int kAttack = 10004;
constexpr int kEffect = 426;
constexpr int kRounds = 2;
constexpr int kPct = 50;
constexpr int kCastAccuracy = 96;
constexpr int kAttackAccuracy = 100;
constexpr int kReducedAccuracy = kAttackAccuracy - kPct;
constexpr float kRate = kPct / 100.0f;
constexpr State kTick = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack},
                                           200, 100, 3000);
    const auto foe = scenario::make_pet(2, "audit foe", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                        120, 100, 3000);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                            160, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

unsigned probe_seed(const std::array<SeerRobot, 2>& robots) {
    // Select a natural seed using the RNG snapshot at the first legal decision,
    // not the raw seed's first output: setup draws, if any, are already past.
    // Need a carrier hit, two threatened misses, then a post-expiry ticket
    // that would also have missed had the 50% gate incorrectly remained.
    for (unsigned seed = 1; seed <= 256; ++seed) {
        Source initial(robots, seed);
        auto oracle = initial.context().rng();
        const int cast_roll = oracle.next() % 100;
        const int same_round = oracle.next() % 100;
        const int window = oracle.next() % 100;
        const int expired = oracle.next() % 100;
        if (cast_roll < kCastAccuracy && same_round >= kReducedAccuracy &&
            window >= kReducedAccuracy && expired >= kReducedAccuracy) return seed;
    }
    CHECK(false, "expected a natural seed with a carrier hit and three discriminating attack tickets");
    return 0;
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && !skill.must_hit &&
              skill.accuracy == kCastAccuracy && skill.priority == 0 && skill.power == 0 && skill.maxPP == 20,
          "keep 27017's original non-must-hit cast and native accuracy");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "base priority is the only selection clause and there are no carry effects");
    const auto& effect = check_native(skill, kEffect, {kRounds, kPct});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "426 is the sole native one-shot cast");
    return effect.logic;
}

void check_attack(const Skills& skill) {
    CHECK(skill.id == kAttack && skill.type == SkillType::Physical && skill.accuracy == kAttackAccuracy &&
              !skill.must_hit && skill.critical_strike_rate == 0.0f && skill.priority == 0 &&
              skill.effectBranches().empty() && skill.carryEffects.empty(),
          "the real plain attack must neither bypass dodge nor roll a separate effect or crit");
}

void check_rate(const BattleContext& ctx, float expected) {
    CHECK(ctx.ws.dodge_rate[kOwner] == expected && ctx.ws.dodge_rate[kFoe] == 0.0f,
          "owner's real dodge rate should be " << expected << ", was " << ctx.ws.dodge_rate[kOwner]);
}

enum class Window { Live, Inactive, Removed };

void check_tick(const BattleContext& ctx, int start, EffectFn cast, Window expected) {
    int live = 0;
    for (const auto& [key, node] : ctx.skills_effects.at(kTick, kOwner)) {
        (void)key;
        if (node.getEffectId() != kEffect) continue;
        CHECK(expected != Window::Removed, "426 ROUND_START tick must be removed after cleanup");
        if (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        ++live;
        CHECK(node.isRoundEffect() && !node.isActionOneShot() && !node.once_ && node.owner() == kOwner &&
                  node.source_id_ == kEffect && node.getTriggerState() == kTick && node.scope_ == EffectScope::ON_STAGE &&
                  node.getRegisteredRound() == start && node.getDurationRounds() == kRounds,
              "426 retained the original first-mover window and caster binding");
        const auto& effect = *node.getEffect();
        CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
               effect.args.owned_int_args == std::vector{kOwner, kFoe, kPct} &&
               effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{3}),
              "426 uses the audited cast identity and a three-int owned tick slice");
    }
    CHECK_EQ(live, expected == Window::Live ? 1 : 0, "live 426 ROUND_START node in skills_effects");
}

void check_display(const Checkpoint& snapshot) {
    const auto key = std::to_string(static_cast<int>(kTick)) + "_p" + std::to_string(kOwner);
    const auto& buckets = snapshot.state.at("skillEffects");
    CHECK(buckets.contains(key), "fullstate shows the owner's dodge window timing");
    const auto& entries = buckets.at(key).at("effects");
    CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& e) {
        return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("duration") == kRounds &&
               e.at("isExpired") == false && e.at("invalidated") == false;
    }), "fullstate exposes the live 426 entry");
}

int hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].hp();
}

void check_probe(const BattleContext& ctx, std::size_t begin, int before_hp, bool missed) {
    int used = 0, invalid = 0, hit = 0, red = 0, red_hits = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.actor != kFoe || event.target != kOwner) continue;
            switch (event.type) {
                case EventType::EVENT_SKILL_USED:
                    CHECK(event.skill_id == kAttack && !event.used_attribute, "the intended non-must-hit attack was attempted");
                    ++used;
                    break;
                case EventType::EVENT_SKILL_INVALID: ++invalid; break;
                case EventType::EVENT_HIT: ++hit; break;
                case EventType::EVENT_TAKE_DAMAGE:
                    CHECK_EQ(event.damage_kind, static_cast<int>(DamageKind::NORMAL), "the landed probe only deals red damage");
                    red += event.amount;
                    ++red_hits;
                    break;
                default: break;
            }
        }
    }
    CHECK_EQ(used, 1, "one real attack probe per round");
    CHECK_EQ(invalid, missed ? 1 : 0, "the dodge gate routes miss through skill invalidation");
    CHECK_EQ(hit, missed ? 0 : 1, "the observed hit event follows the predicted gate");
    CHECK_EQ(red_hits, missed ? 0 : 1, "miss deals no red damage, hit deals one segment");
    CHECK_EQ(red > 0, !missed, "post-expiry hit lands positive red damage");
    CHECK_EQ(hp(ctx, kOwner), before_hp - red, "actual owner HP tracks the missed or landed attack");
}

void check_cursor(const BattleContext& ctx, const SbsRng& expected) {
    CHECK_EQ(ctx.rng().draw_count(), expected.draw_count(), "only the identified accuracy and red variance draws ran");
    CHECK_EQ(ctx.rng().state(), expected.state(), "live RNG matches the decision snapshot oracle");
}

EffectFn cast_window(Source& source) {
    auto& ctx = source.context();
    const auto cast = check_carrier(ctx.getPet(kOwner).skills[0]);
    check_attack(ctx.getPet(kFoe).skills[0]);
    const auto begin = ctx.tape_.samples().size();
    const int start = ctx.roundCount;
    const int before_hp = hp(ctx, kOwner);
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    check_rate(ctx, 0.0f);
    auto oracle = ctx.rng();
    CHECK(oracle.next() % 100 < kCastAccuracy, "the first post-setup ticket is 27017's own accuracy roll");
    CHECK(oracle.next() % 100 >= kReducedAccuracy, "the second ticket would hit at 100 but misses at 50");
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "426 was applied before the opposing attack");
    CHECK_EQ(ctx.roundCount, start + 1, "the casting round completed");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "27017 spent one PP");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_HIT && event.actor == kOwner && event.target == kFoe;
    }), 1, "the original non-must-hit status move passed its own accuracy gate");
    check_rate(ctx, kRate);
    check_probe(ctx, begin, before_hp, true);
    check_cursor(ctx, oracle); // No independent 426 chance draw; a miss also skips red variance.
    check_tick(ctx, start, cast, Window::Live);
    return cast;
}

void test_window() {
    const auto robots = fixture();
    const unsigned seed = probe_seed(robots);
    Source mother(robots, seed);
    Source direct(robots, seed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto cast = cast_window(mother);
    CHECK(cast_window(direct) == cast, "independent same-seed cast used the same audited native effect");
    const Checkpoint parked(root);
    check_display(parked);
    parked.matches(direct.context(), "independent FSM reached the same live dodge decision");

    // MUT: skip BattleCloneFieldOrdinal::skills_effects on this materialization.
    // The live ROUND_START count fails before generic comparison or replay.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, cast, Window::Live);
    check_rate(replay, kRate);
    parked.matches(replay, "the fork kept the live tick and the immediate dodge value");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling chose the reserve");
    check_tick(switched, start, cast, Window::Removed);
    parked.matches(root, "the switched sibling did not clear the mother");
    parked.matches(replay, "the switched sibling did not clear the replay fork");
    const Checkpoint sibling_parked(switched);
    const auto parked_draws = root.rng().draw_count();

    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not change the parked mother");
        check_rate(root, kRate);
        CHECK_EQ(root.rng().draw_count(), parked_draws, "the fork never consumed a source draw");
        sibling_parked.matches(switched, "the divergent sibling stayed parked");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "independent same-seed FSM agrees after each input");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "both FSMs consumed the same draws");
        CHECK(replay.ws.dodge_rate[kOwner] == direct.context().ws.dodge_rate[kOwner], "both FSMs used the same dodge value");
    };
    for (int offset = 1; offset <= kRounds; ++offset) {
        const bool active = offset < kRounds;
        const auto begin = replay.tape_.samples().size();
        const int before_hp = hp(replay, kOwner);
        auto oracle = replay.rng();
        const int accuracy_ticket = oracle.next() % 100;
        CHECK(accuracy_ticket >= kReducedAccuracy && accuracy_ticket < kAttackAccuracy,
              "the actual accuracy ticket distinguishes active dodge from expired dodge");
        if (!active) (void)oracle.next(); // Landed red attack alone draws for damage variance.
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, start + offset + 1, "each probe advanced a real replay round");
        check_rate(replay, active ? kRate : 0.0f);
        check_probe(replay, begin, before_hp, active);
        check_cursor(replay, oracle);
        check_tick(replay, start, cast, active ? Window::Inactive : Window::Removed);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
