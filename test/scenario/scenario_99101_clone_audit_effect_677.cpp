// Effect 677: real 26270 [677:3] transfers positive stages on actual
// skill use during either AFTER_ACTION timing, not when its user skips.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 26270;
constexpr int kBasic = 10037;
constexpr int kBoost = 20010;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr std::array<State, 2> kTimings{State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 160, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBoost, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_node(const BattleContext& ctx, State timing) {
    for (const auto& [key, n] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (n.getEffectId() == 677 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    for (State timing : kTimings) {
        const auto* n = live_node(ctx, timing);
        CHECK(n, "677 clone materialized both live transfer nodes in skills_effects");
        CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == 3 && n->source_id_ == 677 &&
                  n->scope_ == EffectScope::ON_STAGE && !n->once_, "the exact original on-stage start and duration survive in both timings");
        const auto& e = *n->getEffect();
        CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe} && e.args.owned_vec_offsets == std::vector{0} &&
               e.args.owned_vec_sizes == std::vector{2}), "the exact target and owner are owned by the audited native cast identity");
    }
}

void levels(const BattleContext& ctx, int own, int foe) {
    CHECK(ctx.ability_levels[kOwner][kAttack] == own && ctx.ability_levels[kFoe][kAttack] == foe,
          "the authoritative Attack levels identify who actually owns the boost");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 677, {3}).logic;
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && !move.must_hit,
          "the authentic carrier keeps its own original DB accuracy and payload");
    check_native(pet(ctx, kFoe).skills[0], 4, {kAttack, 100, 2});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    levels(ctx, 0, 2);
    const int start = ctx.roundCount;
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the genuine caster used one PP");
    levels(ctx, 2, 0);
    check_window(ctx, start, fn);
    return fn;
}

void test_window() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "same-seed direct play created the exact original two transfer nodes");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the genuine first transfer reached an equal live decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the branch retained the real transferred stage and continuing window");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_node(other, kTimings[0]) && !live_node(other, kTimings[1]),
          "a real caster switch clears only the alternate window");
    levels(other, 0, 2);
    parked.matches(root, "the sibling did not evict the original stages or live nodes");
    parked.matches(replay, "the sibling did not change the continuing replay");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe, int slot = 0) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner, slot);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        control.matches(direct.context(), "fork inputs do not advance the control");
        parked.matches(root, "the parked mother retained its stages and live nodes");
        switched.matches(other, "the alternate owner and its foe are independent");
        submit(direct, kOwner, owner, slot);
        submit(direct, kFoe, foe);
        Checkpoint(direct.context()).matches(replay, "direct play matches actual stages, PP, HP, RNG, timers and effects");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(Action::Skip, Action::SelectSkill);
    levels(replay, 2, 2);
    check_window(replay, start, fn);
    both(Action::SelectSkill, Action::Skip, 1);
    levels(replay, 4, 0);
    CHECK(!live_node(replay, kTimings[0]) && !live_node(replay, kTimings[1]), "both original timers reached their exact end");
    both(Action::Skip, Action::SelectSkill);
    both(Action::SelectSkill, Action::Skip, 1);
    levels(replay, 4, 2);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
