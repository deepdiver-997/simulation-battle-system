// Effect 571: full 26080 [571:2,300] sets an actual delayed damage
// window. Recasting refreshes without stacking; the eventual active target is hit.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 26080, kBasic = 10037, kDelay = 2, kAmount = 300;
constexpr State kTiming = State::BATTLE_ROUND_REDUCTION_ALL_ROUND_MINUS;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3300);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3300);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 3700);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* window(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, n] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (n.getEffectId() != 571 || !n.isRoundEffect() || n.isExpired(ctx.roundCount) ||
            n.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!found, "a real recast keeps only one live delayed node");
        found = &n;
    }
    return found;
}

void check_window(const BattleContext& ctx, int cast, EffectFn fn) {
    const auto* n = window(ctx);
    CHECK(n, "571 clone materialized the actual live delayed detonation node");
    CHECK(n->getRegisteredRound() == cast + 1 && n->getDurationRounds() == kDelay && n->source_id_ == 571 &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_, "the original next-round window and source remain unchanged");
    const auto& e = *n->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kAmount, cast + kDelay} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{4}),
          "the tagged tick owns the original amount and exact detonation round");
}

void play(auto& battle, bool cast, bool trigger, bool switch_foe = false) {
    const auto& ctx = battle.context();
    const int target = switch_foe ? 1 : ctx.on_stage[kFoe];
    const int hp = ctx.seerRobot[kFoe].elfPets[target].hp();
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, cast ? Action::SelectSkill : Action::Skip);
    submit(battle, kFoe, switch_foe ? Action::ChoosePet : Action::Skip, switch_foe ? 1 : 0);
    fresh_decision(ctx);
    CHECK_EQ(ctx.on_stage[kFoe], target, "the actual selected target is now in stage");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - int(cast), "only a true arming cast spends PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::FIXED) && e.amount == kAmount &&
               e.state == static_cast<int>(kTiming);
    }), trigger ? 1 : 0, "only the exact detonation round deals one original fixed segment at round decrement");
    CHECK_EQ(pet(ctx, kFoe).hp(), hp - (trigger ? kAmount : 0), "actual HP reflects the single delayed hit, never a stack");
}

EffectFn prepare(Source& battle) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 571, {kDelay, kAmount}).logic;
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && !move.must_hit,
          "use the original complete DB attribute carrier with its native hit rules");
    const int cast = ctx.roundCount;
    play(battle, true, false);
    check_window(ctx, cast, fn);
    return fn;
}

void test_window() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = prepare(mother);
    CHECK(prepare(direct) == fn, "independent straight play reached an identical real armed decision");
    const auto& root = mother.context();
    const int start_cast = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both full DB casts produced the same live detonation state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start_cast, fn);
    parked.matches(replay, "the branch retained the original active detonation window exactly");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    play(*sibling, false, false);
    play(*sibling, false, true, true);
    CHECK(other.seerRobot[kFoe].elfPets[0].hp() == pet(root, kFoe).hp() && !window(other),
          "at the original detonation only the actual alternate target lost HP, and its window expired");
    parked.matches(root, "the alternate time and target did not detonate the original charge");
    parked.matches(replay, "the alternate branch left replay's original window intact");
    const Checkpoint switched(other);

    for (const auto [cast, trigger] : std::array<std::pair<bool, bool>, 4>{{{true, false}, {false, false}, {false, true}, {false, false}}}) {
        const int turn = replay.roundCount;
        const Checkpoint control(direct.context());
        play(*fork, cast, trigger);
        if (cast) check_window(replay, turn, fn);
        if (trigger) CHECK(!window(replay), "the sole refreshed window is over immediately after its detonation");
        control.matches(direct.context(), "the fork did not advance its independent control");
        parked.matches(root, "rearming or detonation does not change the parked original");
        switched.matches(other, "the original alternate-target detonation stayed isolated");
        play(direct, cast, trigger);
        Checkpoint(direct.context()).matches(replay, "real damage, PP, stages, time buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
