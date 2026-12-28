// Effect 1044: real 31836 [1044:2] transfers a real boost before it
// opens its common AMP window. Preserve the existing InRounds start.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 31836;
constexpr int kBoost = 20010;
constexpr int kAttack = 10037;
constexpr int kAttackStat = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 100, 3500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 150, 100, 3500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBoost, kAttack, kAttack, kAttack, kAttack}, 100, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    for (const auto& [key, node] : ctx.skills_effects.at(State::BATTLE_ROUND_START, kOwner)) {
        (void)key;
        if (node.getEffectId() == 1044 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
            node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_tick(const BattleContext& ctx, int start, EffectFn cast) {
    const auto* node = live_tick(ctx);
    CHECK(node, "1044 clone retained the live common AMP node in skills_effects");
    const auto& effect = *node->getEffect();
    CHECK(node->source_id_ == 1044 && node->scope_ == EffectScope::ON_STAGE && !node->once_ &&
              node->getRegisteredRound() == start && node->getDurationRounds() == 2,
          "the original window keeps its start, source and duration");
    CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe, 100} &&
           effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{3}),
          "the live tick uses the audited cast identity and its exact owned payload");
}

EffectFn prepare(Source& source, bool opponent_boosts) {
    auto& ctx = source.context();
    const auto& skill = ctx.getPet(kOwner).skills[0];
    const auto cast = check_native(skill, 1044, {2}).logic;
    check_native(ctx.getPet(kFoe).skills[0], 4, {kAttackStat, 100, 2});
    CHECK(skill.id == kMove && skill.accuracy == 95 && !skill.must_hit, "the real attack remains unmodified");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, opponent_boosts ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kAttackStat], opponent_boosts ? 2 : 0, "only a real boost establishes the drain condition");
    const int start = ctx.roundCount;
    const int before_hp = ctx.getPet(kFoe).hp();
    const int pp = skill.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.getPet(kFoe).hp() < before_hp && skill.pp == pp - 1, "the original attack hit and spent PP");
    CHECK_EQ(ctx.ability_levels[kOwner][kAttackStat], opponent_boosts ? 2 : 0, "the actual positive stage is transferred");
    CHECK_EQ(ctx.ability_levels[kFoe][kAttackStat], 0, "the foe keeps no positive Attack stage after transfer");
    if (opponent_boosts) check_tick(ctx, start, cast);
    else CHECK(!live_tick(ctx), "an attack with no transferable stat boost opens no amplifier window");
    return cast;
}

int hp(const BattleContext& ctx) { return ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp(); }

void test_window() {
    Source empty(fixture(), 1234u);
    prepare(empty, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto cast = prepare(mother, true);
    CHECK(prepare(direct, true) == cast, "direct play uses the same audited cast identity");
    const auto& ctx = mother.context();
    const int start = ctx.roundCount - 1;
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent play reached the same live amp decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, cast);
    parked.matches(replay, "the clone retains the real transferred stage and amplifier");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(sibling->context());
    CHECK(sibling->context().on_stage[kOwner] == 1 && !live_tick(sibling->context()), "only the switch branch loses the amp");
    parked.matches(ctx, "the mother retained its old boost and live window");
    parked.matches(replay, "the other branch retained its old boost and live window");
    const Checkpoint switched(sibling->context());
    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "the clone did not advance the independent control");
        parked.matches(ctx, "the source stayed parked");
        switched.matches(sibling->context(), "the switched branch stayed parked");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same physical red damage and state through both real rounds");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    for (bool boosted : {true, false}) {
        const int before = hp(replay);
        both(kOwner, Action::SelectSkill, 1);
        both(kFoe, Action::Skip);
        fresh_decision(replay);
        const int base = replay.ws.guard_detect_damage[kFoe];
        CHECK(base > 0 && replay.ws.guard_detect_happened[kFoe], "real guard-detect observed unmodified red damage");
        CHECK_EQ(replay.resolvedDamage.addPct, boosted ? 100 : 0, "1044 uses the common AMP stage only while live");
        CHECK_EQ(before - hp(replay), (boosted ? 2 : 1) * base, "the exact amplified damage reached authoritative HP");
        CHECK(!live_tick(replay), "the original next decision is outside the two-round InRounds window");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
