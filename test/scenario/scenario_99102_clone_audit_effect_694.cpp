// Effect 694: full real 23922 [694,585]/[2,1,1,1,1,1,1]. The live tier-nine
// guarantee outranks actual +3 priority without adding a numeric priority.
// Preserve the existing DB's InRounds start, including the cast round.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 23922;
constexpr int kBasic = 10037;
constexpr int kQuick = 10630;
constexpr int kAgility = 20017;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 220, 100, 2800);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 2800);
    const auto foe = scenario::make_pet(3, "audit fixture", {kAgility, kQuick, kBasic, kBasic, kBasic}, 100, 100, 2800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

EffectFn carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.priority == 0 && move.accuracy == 100 && move.must_hit &&
              move.type == SkillType::Attribute, "the authentic carrier retains zero cast priority and original accuracy");
    const auto& effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(effects.size(), 2u, "both original guarantee and stat clauses remain assembled");
    CHECK((effects[0].effect.id == 694 && effects[0].effect.args.owned_int_args.size() == 3 &&
              effects[0].effect.args.owned_int_args[2] == 2 && effects[1].effect.id == 585 &&
              effects[1].effect.args.owned_int_args.size() == 8 &&
              std::all_of(effects[1].effect.args.owned_int_args.begin() + 2, effects[1].effect.args.owned_int_args.end(),
                          [](int stage) { return stage == 1; }) &&
              EffectFactory::is_clone_audited(effects[0].effect) && EffectFactory::is_clone_audited(effects[1].effect)),
          "both authentic argument slices are native and audited");
    CHECK(move.selection_effects().size() == 1 && Skills::is_base_priority_effect(move.selection_effects().front().effect),
          "the cast uses only the original base-priority selection node");
    CHECK(pet(ctx, kFoe).skills[1].id == kQuick && pet(ctx, kFoe).skills[1].priority == 3,
          "the opponent's real +3 numerical priority is untouched");
    return effects[0].effect.logic;
}

const ContinuousEffect* live_node(const BattleContext& ctx) {
    for (const auto& [key, n] : ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kOwner)) {
        (void)key;
        if (n.getEffectId() == 694 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* n = live_node(ctx);
    CHECK(n, "694 clone materialized the live tier-nine guaranteed-first node");
    CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == 2 && n->source_id_ == 694 &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_, "the original InRounds window keeps its start, duration and scope");
    const auto& e = *n->getEffect();
    CHECK(e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra,
          "the live tier node has the exact audited native identity");
    CHECK((e.args.owned_int_args == std::vector{kOwner, kFoe, 9} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{3}),
          "the tier and both sides are original tagged data: " << nlohmann::json(e.args.owned_int_args).dump()
              << " group " << nlohmann::json(e.args.owned_vec_sizes).dump());
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto fn = carrier(ctx);
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], 2, "a real attribute skill strengthened the opposing speed");
    const int start = ctx.roundCount;
    const int hp = pet(ctx, kFoe).hp();
    const int pp = pet(ctx, kOwner).skills[0].pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() == hp && pet(ctx, kOwner).skills[0].pp == pp - 1 &&
              ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1,
          "the real first-move attribute carrier spent a PP without red damage");
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i], 1, "the intact 585 companion really raised each stat stage");
    }
    check_window(ctx, start, fn);
    return fn;
}

void test_guarantee() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "same-seed direct play installed the same live tier and cast identity");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same authentic live window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the branch retained the real tier-nine bonus and companion outcome");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_node(other), "the replacement owner loses the tier on its branch");
    parked.matches(root, "switching did not clear the mother's guarantee");
    parked.matches(replay, "switching did not clear the replay's guarantee");
    const Checkpoint switched(other);
    for (bool guaranteed : {true, false}) {
        const int hp = pet(replay, kFoe).hp();
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, 1);
        submit(*fork, kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        before.matches(direct.context(), "fork inputs did not modify independent play");
        parked.matches(root, "the original stat stages and tier window stayed parked");
        switched.matches(other, "the separate switch result stayed independent");
        submit(direct, kOwner, Action::SelectSkill, 1);
        submit(direct, kFoe, Action::SelectSkill, 1);
        Checkpoint(direct.context()).matches(replay, "actual order, damage, HP, PP, stages, timers, RNG and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(replay.ws.preemptive_level[kOwner], 0, "tier-nine does not add numerical priority to the real basic attack");
        CHECK_EQ(replay.ws.preemptive_level[kFoe], 3, "the genuine opposing +3 stays numerical priority");
        CHECK_EQ(replay.ws.guaranteed_first[kOwner], guaranteed ? 9 : 0, "the actual guarantee tier is separate from numeric priority");
        CHECK(replay.ws.preemptive_right == (guaranteed ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2) &&
                  pet(replay, kFoe).hp() < hp, "the ordinary attack beat the +3 move only during the live window");
        CHECK(!live_node(replay), "the cast plus one follow-up matches the original InRounds two-round window");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_guarantee();
}
