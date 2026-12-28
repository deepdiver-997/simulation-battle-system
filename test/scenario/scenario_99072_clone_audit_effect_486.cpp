// Effect 486: real 26058 [486:2] installs two next-round hit-window
// nodes. Real Defense boosts remain on the foe but do not reduce red
// damage during either first- or second-move execution in that window.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 26058;
constexpr int kBasic = 10037;
constexpr int kDefenseMove = 20052;
constexpr int kAttackMove = 20010;
constexpr int kDefense = static_cast<int>(NumericalPropertyIndex::DEFENSE);
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr std::array<State, 2> kTimings{State::BATTLE_FIRST_BEFORE_SKILL_HIT, State::BATTLE_SECOND_BEFORE_SKILL_HIT};

std::array<SeerRobot, 2> fixture(bool first, bool defense) {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, first ? 200 : 80, 180, 3000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 160, 180, 3000);
    const auto foe = scenario::make_pet(3, "audit fixture",
                                       {defense ? kDefenseMove : kAttackMove, kBasic, kBasic, kBasic, kBasic}, 100, 80, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_node(const BattleContext& ctx, State timing) {
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() == 486 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
            node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    for (const auto timing : kTimings) {
        const auto* node = live_node(ctx, timing);
        CHECK(node, "486 clone materialized both live ignore-boost nodes in skills_effects");
        CHECK(node->source_id_ == 486 && node->scope_ == EffectScope::ON_STAGE && !node->once_ &&
                  node->getRegisteredRound() == start && node->getDurationRounds() == 2,
              "both original next-round nodes keep timing, duration and scope");
        const auto& e = *node->getEffect();
        CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe} &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{2}),
              "both timed callbacks retain the audited cast identity and exact tagged owned payload");
    }
}

void check_expired(const BattleContext& ctx) {
    for (auto timing : kTimings) CHECK(!live_node(ctx, timing), "there is no live window in either hit bucket");
}

EffectFn open_window(Source& source, bool defense) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 486, {2}).logic;
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && !move.must_hit,
          "use the entire unmodified 26058 property carrier");
    check_native(pet(ctx, kFoe).skills[0], 4, {defense ? kDefense : kAttack, 100, 2});
    const int round = ctx.roundCount;
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the real carrier used a PP");
    CHECK_EQ(ctx.ability_levels[kFoe][kDefense], defense ? 2 : 0, "a genuine foe move established the chosen defense control");
    check_window(ctx, round + 1, fn);
    return fn;
}

void test_window(bool first) {
    Source mother(fixture(first, true), 1234u);
    Source direct(fixture(first, true), 1234u);
    Source baseline(fixture(first, false), 1234u);
    const auto fn = open_window(mother, true);
    CHECK(open_window(direct, true) == fn && open_window(baseline, false) == fn,
          "both controls retained the same audited window identity");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the matching boost and window decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the branch kept both live nodes and the real defensive stage");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "the sibling alone switched owners");
    check_expired(other);
    parked.matches(root, "clearing both nodes in the sibling did not clear the mother");
    parked.matches(replay, "clearing both nodes in the sibling did not clear replay");
    const Checkpoint switched(other);

    for (bool pierces : {true, true, false}) {
        const int before = pet(replay, kFoe).hp();
        const int base_hp = pet(baseline.context(), kFoe).hp();
        const auto before_direct = Checkpoint(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, 1);
        submit(*fork, kFoe, Action::SelectSkill);
        fresh_decision(replay);
        before_direct.matches(direct.context(), "fork inputs do not advance independent play");
        parked.matches(root, "using the durable window did not advance the parked source");
        switched.matches(other, "the switch sibling stayed separate");
        submit(direct, kOwner, Action::SelectSkill, 1);
        submit(direct, kFoe, Action::SelectSkill);
        submit(baseline, kOwner, Action::SelectSkill, 1);
        submit(baseline, kFoe, Action::SelectSkill);
        fresh_decision(baseline.context());
        Checkpoint(direct.context()).matches(replay, "same-seed real damage and state agree per replay round");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK(replay.ws.preemptive_right == (first ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
              "the genuine speed ordering exercises the intended before-hit bucket");
        const int red = before - pet(replay, kFoe).hp();
        const int unboosted = base_hp - pet(baseline.context(), kFoe).hp();
        CHECK(replay.ability_levels[kFoe][kDefense] > 0 && baseline.context().ability_levels[kFoe][kDefense] == 0,
              "piercing reads a temporary view and does not clear Defense from the target");
        CHECK(red > 0 && (pierces ? red == unboosted : red < unboosted),
              "actual red damage ignores live Defense only during the original two rounds");
        if (replay.roundCount < start + 2) check_window(replay, start, fn);
        else check_expired(replay);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window(true);
    test_window(false);
}
