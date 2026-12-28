// Effect 922: whole 25587 [191,922,843] moves real owner declines to
// the opponent at ROUND_END, with genuine immunity/expiry controls.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 25587, kGrowl = 20002, kAimDrop = 10836, kMist = 20012, kAttack = 10037;
constexpr int kAtk = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK), kAim = 5, kDuration = 4;
constexpr auto kTiming = State::BATTLE_ROUND_END;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 100, 3500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 180, 100, 3500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kGrowl, kAimDrop, kMist, kAttack, kAttack}, 100, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* tick(const BattleContext& ctx) {
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (node.getEffectId() == 922 && !node.isExpired(ctx.roundCount) && node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_tick(const BattleContext& ctx, int cast) {
    const auto* n = tick(ctx);
    CHECK(n, "922 clone materialized the original live ROUND_END feedback window");
    const auto& e = *n->getEffect();
    CHECK(n->getTriggerState() == kTiming && n->getRegisteredRound() == cast && n->getDurationRounds() == kDuration &&
              n->owner() == kOwner && n->source_id_ == 922 && n->scope_ == EffectScope::ON_STAGE && !n->once_ &&
              n->isRoundEffect(), "the actual manually registered starting round, duration, and scope are intact");
    CHECK(EffectFactory::is_clone_audited(e) && e.left_round == -1 && !e.args.extra &&
              e.args.owned_int_args == std::vector({kOwner, kFoe}), "the native timed node owns the original sides and preserves left_round");
}

int stage_events(const BattleContext& ctx, std::size_t from, int target, int stat, int delta, State state) {
    return count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == target && e.stat_index == stat &&
               e.level_delta == delta && e.state == static_cast<int>(state);
    });
}

int prepare(Source& fight, bool mist) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit &&
              move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(), "use original whole 25587");
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.effectBranches().size() == 1 && hit.size() == 3, "the entire 191-922-843 carrier remains assembled");
    const auto clause = [&](std::size_t slot, int id, std::vector<int> args) {
        const auto& e = hit[slot].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !e.args.extra && e.args.owned_int_args == args,
              "the exact native payload is retained for " << id);
    };
    clause(0, 191, {kOwner, kFoe, 4});
    clause(1, 922, {kOwner, kFoe, 4});
    clause(2, 843, {kOwner, kFoe, 2, 2});
    check_native(pet(ctx, kFoe).skills[0], 5, {kAtk, 100, -1});
    check_native(pet(ctx, kFoe).skills[1], 5, {kAim, 100, -1});
    check_native(pet(ctx, kFoe).skills[2], 47, {5});
    submit(fight, kOwner, Action::Skip);
    submit(fight, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kAim], -1, "real prior red hit set one native Accuracy decline");
    if (mist) {
        submit(fight, kOwner, Action::Skip);
        submit(fight, kFoe, Action::SelectSkill, 2);
        fresh_decision(ctx);
        CHECK(ctx.is_immune(kFoe, ImmunityType::STAT_DROP, kTiming), "real Mist protects the opposing recipient before feedback");
    }
    const auto from = ctx.tape_.samples().size();
    const int cast = ctx.roundCount;
    submit(fight, kOwner, Action::SelectSkill);
    submit(fight, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(move.pp == 4 && pet(ctx, kFoe).skills[0].pp == 39, "original full cast and opposing actual Growl both spent PP");
    for (int stat : {kAtk, kAim}) {
        CHECK_EQ(stage_events(ctx, from, kOwner, stat, 1, kTiming), 1, "the real window clears each own decline at round end");
        CHECK_EQ(stage_events(ctx, from, kFoe, stat, -1, kTiming), int(!mist), "only the real Mist blocks the reflected pair, not the self clear");
        CHECK(ctx.ability_levels[kOwner][stat] == 0 && ctx.ability_levels[kFoe][stat] == (mist ? 0 : -1),
              "canonical and actual event results match the real reflection or Mist control");
    }
    CHECK(ctx.is_immune(kOwner, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, static_cast<int>(AbnormalStatusId::Burn)),
          "the original 191 ward was really installed by the full carrier");
    check_tick(ctx, cast);
    return cast;
}

void play(auto& fight, bool feedback, bool attack = false) {
    const auto& ctx = fight.context();
    const int stage = ctx.ability_levels[kFoe][kAtk], hp = pet(ctx, kFoe).hp(), pp = pet(ctx, kFoe).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, attack ? Action::SelectSkill : Action::Skip, attack ? 1 : 0);
    submit(fight, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, pp - 1, "the opposing actual decline every time costs real PP");
    if (attack) CHECK(ctx.ws.preemptive_level[kOwner] == 2 && pet(ctx, kFoe).hp() < hp,
                      "the genuine red follow-up also receives original 843 runtime priority");
    CHECK_EQ(ctx.ability_levels[kOwner][kAtk], feedback ? 0 : -1, "922_ACTUAL_ROUND_END_FEEDBACK: clear the genuine Growl decline only in the live window");
    CHECK_EQ(ctx.ability_levels[kFoe][kAtk], stage - int(feedback), "the actual target receives exactly the transferred decline");
    CHECK_EQ(stage_events(ctx, from, kFoe, kAtk, -1, kTiming), int(feedback), "only the real live 922 window emits the reflected decline");
}

void test_feedback() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), warded(fixture(), 1234u);
    prepare(warded, true);
    const int cast = prepare(mother, false), straight = prepare(direct, false);
    CHECK_EQ(cast, straight, "independent genuine dual declines park at the same boundary");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "original dual feedback reproduced in independent play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, cast);
    parked.matches(replay, "both real reflected stages and exact running window are materialized");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !tick(other) && other.ability_levels[kOwner][kAtk] == -1 && other.ability_levels[kFoe][kAtk] == -1,
          "real caster switch disables just the sibling's feedback to the enemy");
    parked.matches(root, "the switched branch did not touch the original declines");
    parked.matches(replay, "the switched branch did not advance the replay");
    const Checkpoint switched(other);
    for (int i = 0; i < kDuration; ++i) {
        const bool live = i < kDuration - 1;
        const Checkpoint before(direct.context());
        play(*fork, live, i == 0);
        before.matches(direct.context(), "replay does not advance independent straight play");
        parked.matches(root, "replay cannot change the original live window");
        switched.matches(other, "replay cannot change the alternate reserve");
        play(direct, live, i == 0);
        Checkpoint(direct.context()).matches(replay, "true HP, PP, raw stages and buckets agree with independent RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly timers agree");
    }
    CHECK(!tick(replay), "actual feedback window is gone after its original round boundary");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_feedback();
}
