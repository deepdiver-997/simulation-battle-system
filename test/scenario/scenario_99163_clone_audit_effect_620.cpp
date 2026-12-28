// Effect 620: complete 26026 [48,47,620] adds exactly 5/16 critical
// chance to actual attacks inside its original, cloneable three-round window.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 26026, kBasic = 10037, kRounds = 3, kSteps = 5;
constexpr float kChancePct = 31.25f;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3800);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 3800);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live(const BattleContext& ctx) {
    for (const auto& [key, n] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (n.getEffectId() == 620 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* n = live(ctx);
    CHECK(n, "620 clone materialized the actual live critical chance node");
    CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == kRounds && n->source_id_ == 620 &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_, "the native InRounds lifetime and stage binding are unchanged");
    const auto& e = *n->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kRounds, kSteps} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{4}),
          "the original side, rounds and numerator payload survives as owned native data");
}

struct Samples final : ChanceResolver {
    std::vector<ChancePick> picks;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "the passive observer cannot force any critical outcome");
        return 0;
    }
    void record_sample(const ChancePoint& p, int outcome) override {
        if (p.kind == ChanceSiteKind::Engine && p.rule_id == static_cast<int>(EngineChanceRule::CriticalHit)) picks.push_back({p, outcome});
    }
};

bool attack(auto& battle, bool in_window) {
    auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[1];
    const int hp = pet(ctx, kFoe).hp(), pp = move.pp;
    Samples samples;
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    submit(battle, kOwner, Action::SelectSkill, 1);
    submit(battle, kFoe, Action::Skip);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK(move.id == kBasic && move.critical_strike_rate == 0.0f && move.pp == pp - 1 && pet(ctx, kFoe).hp() < hp,
          "the authentic zero-base-crit attack actually hit and paid its finite PP");
    CHECK_EQ(ctx.ws.crit_rate_add[kOwner], in_window ? kChancePct : 0.0f, "the real original numerator adds 31.25 percent only during the window");
    CHECK_EQ(samples.picks.size(), in_window ? 1u : 0u, "outside the window the real zero-base skill does not draw a crit result");
    bool crit = false;
    if (in_window) {
        const auto& [p, result] = samples.picks.front();
        CHECK((p.actor == kOwner && p.target == kFoe && p.subsite_id == 0 && p.draw == ChanceDraw::LegacyModulo &&
               p.options == std::vector<ChanceOption>{{1,3125}, {0,6875}} && (result == 0 || result == 1)),
              "the natural engine crit site gets exactly the genuine 5/16 weighting");
        crit = result != 0;
    }
    CHECK_EQ(ctx.resolvedDamage.isCrit, crit, "the delivered critical result matches the actual unforced engine sample");
    CHECK_EQ(hp - pet(ctx, kFoe).hp(), ctx.ws.raw_attack_damage[kOwner], "real HP reconciles the resulting red damage");
    return crit;
}

EffectFn prepare(Source& battle) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit &&
              hit.size() == 3, "the whole original 26026 keeps its real hit behavior and all three native effects");
    const auto clause = [&](int i, int id, std::vector<int> args) {
        const auto& e = hit[i].effect;
        CHECK(e.id == id && e.args.owned_int_args == args && !Skills::is_parsed_unit_effect(e) &&
                  !e.args.extra && EffectFactory::is_clone_audited(e), "keep the original exact native clause for " << id);
    };
    clause(0, 48, {kOwner, kFoe, 4});
    clause(1, 47, {kOwner, kFoe, 4});
    clause(2, 620, {kOwner, kFoe, kRounds, kSteps});
    const int pp = move.pp, start = ctx.roundCount;
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && ctx.ws.crit_rate_add[kOwner] == kChancePct, "the true attribute cast paid PP and wrote its original immediate slot");
    CHECK(ctx.is_immune(kOwner, ImmunityType::STAT_DROP, State::BATTLE_FIRST_SKILL_EFFECT) &&
              std::ranges::any_of(ctx.rule_center_.entries(), [&](const auto& t) {
                  return t.target == kOwner && t.category == RuleCategory::IMMUNE &&
                         t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
                         t.tier == static_cast<int>(ImmunityTier::Ancient) && !ctx.rule_center_.is_expired(t, ctx.roundCount);
              }), "the unchanged real 47 and 48 grants are both active");
    const auto fn = hit[2].effect.logic;
    check_window(ctx, start, fn);
    return fn;
}

void test_crit() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = prepare(mother);
    CHECK(prepare(direct) == fn, "both original full casts reach the same real live crit window");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent direct play reproduced the original actual control window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the cloned decision retains both wards and the live native crit node");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live(other), "only the real alternate switch removed its own crit node");
    attack(*sibling, false);
    parked.matches(root, "the other attack did not advance or invalidate the parked crit window");
    parked.matches(replay, "the alternate normal attack did not change replay");
    const Checkpoint switched(other);

    int crits = 0;
    for (bool boosted : {true, true, false, false}) {
        const Checkpoint control(direct.context());
        const bool critical = attack(*fork, boosted);
        crits += critical;
        control.matches(direct.context(), "the replay does not advance its independent natural critical draws");
        parked.matches(root, "the original live crit window and input are unchanged");
        switched.matches(other, "the reserve action remains separate");
        const bool straight = attack(direct, boosted);
        CHECK_EQ(straight, critical, "actual same-seed draws and their red results agree across games");
        Checkpoint(direct.context()).matches(replay, "actual PP, HP, stages, buckets, RNG and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
    CHECK(crits > 0 && !live(replay), "the fixed seed naturally exercises a real critical and proves the window elapsed");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_crit();
}
