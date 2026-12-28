// Effect 849: true 19698 [849:3,3] rolls three distinct weakening
// slots for the cast and for later actual uses, including an attribute use.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 19698;
constexpr int kBasic = 10037;
constexpr int kAgility = 20017;
constexpr std::array<State, 2> kTimings{State::BATTLE_FIRST_BEFORE_SKILL_HIT, State::BATTLE_SECOND_BEFORE_SKILL_HIT};
using Stages = std::array<int, BattleContext::kAbilityLevelSlotCount>;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAgility, kBasic, kBasic, kBasic}, 200, 100, 2700);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 2700);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 2700);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Stages levels(const BattleContext& ctx) {
    Stages result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = ctx.ability_levels[kFoe][i];
    return result;
}

const ContinuousEffect* live_tick(const BattleContext& ctx, State timing) {
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() == 849 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
            node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    for (const auto timing : kTimings) {
        const auto* n = live_tick(ctx, timing);
        CHECK(n, "849 clone materialized both live pre-hit weakening nodes in skills_effects");
        CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == 3 && n->source_id_ == 849 &&
                  n->scope_ == EffectScope::ON_STAGE && !n->once_, "the original immediate-plus-window semantics and scope remain");
        const auto& e = *n->getEffect();
        CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, 3} && e.args.owned_vec_offsets == std::vector{0} &&
               e.args.owned_vec_sizes == std::vector{3}), "original target and random-count data are owned and tagged");
    }
}

void check_drops(const BattleContext& ctx, const Stages& before, std::size_t from, int expected, State timing) {
    std::array<bool, BattleContext::kAbilityLevelSlotCount> seen{};
    const auto after = levels(ctx);
    const int drops = count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_STAT_CHANGED || e.target != kFoe) return false;
        CHECK(e.stat_index >= 0 && static_cast<std::size_t>(e.stat_index) < seen.size() && !seen[e.stat_index] &&
                  e.state == static_cast<int>(timing) && e.level_delta == -1 && e.level_after == after[e.stat_index],
              "each chosen real weakening is distinct and emitted at the original timing");
        seen[e.stat_index] = true;
        return true;
    });
    CHECK_EQ(drops, expected, "the original skill-use gate controls exactly three actual drops");
    for (std::size_t i = 0; i < seen.size(); ++i) {
        CHECK_EQ(after[i], before[i] - (seen[i] ? 1 : 0), "the actual stages reconcile the exact random event slots");
    }
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto& skill = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(skill, 849, {3, 3}).logic;
    CHECK(skill.id == kMove && skill.power == 150 && skill.accuracy == 95 && skill.must_hit,
          "use the original full DB carrier unchanged");
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const int hp = pet(ctx, kFoe).hp();
    const int pp = skill.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && skill.pp == pp - 1, "the real red cast landed and paid PP");
    check_drops(ctx, Stages{}, from, 3, State::BATTLE_FIRST_SKILL_EFFECT);
    check_window(ctx, round, fn);
    return fn;
}

void test_weakening() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "direct play reached the same seeded original pre-hit node");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the actual initial dropped slots match straight play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "both original timed nodes and exact RNG history were cloned");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto begin = other.tape_.samples().size();
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && pet(other, kFoe).hp() == 2700,
          "only the alternate genuine reserve was weakened by the attribute use, not damaged");
    check_drops(other, Stages{}, begin, 3, State::BATTLE_FIRST_BEFORE_SKILL_HIT);
    parked.matches(root, "extra random draws in another branch did not alter the mother");
    parked.matches(replay, "a different target did not move replay's RNG");
    const Checkpoint switched(other);
    const auto both = [&](Action action, int slot, int drop_count) {
        const auto before_stages = levels(replay);
        const auto from = replay.tape_.samples().size();
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, action, slot);
        submit(*fork, kFoe, Action::Skip);
        fresh_decision(replay);
        check_drops(replay, before_stages, from, drop_count, State::BATTLE_FIRST_BEFORE_SKILL_HIT);
        control.matches(direct.context(), "the fork cannot advance the direct RNG or levels");
        parked.matches(root, "the original weakening window and seeded result remain parked");
        switched.matches(other, "the alternate target's stages stayed independent");
        submit(direct, kOwner, action, slot);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "actual pre-hit choices, HP, PP, stages, RNG, buckets and events match direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "seeded draw count matches across replay");
    };
    both(Action::SelectSkill, 1, 3);
    check_window(replay, start, fn);
    both(Action::Skip, 0, 0);
    CHECK(!live_tick(replay, kTimings[0]) && !live_tick(replay, kTimings[1]), "both original live windows expired together");
    both(Action::SelectSkill, 2, 0);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_weakening();
}
