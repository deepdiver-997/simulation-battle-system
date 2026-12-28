// Effect 1164: real 30689 [1164,582]/[2] reverses positive stages and
// only takes the round-break fallback if the opposing reversal does not land.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 30689, kBasic = 10037, kWard = 28169, kRound = 28278, kAgility = 20017;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kWard, kBasic, kBasic, kBasic}, 200, 100, 4000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kRound, kAgility, kBasic, kBasic, kBasic}, 100, 100, 4000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool seal(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id == 936 && t.source_owner == kFoe && t.target == kOwner && t.remaining_rounds > 0) return true;
    }
    return false;
}

int live(const BattleContext& ctx, State state, int owner, int id) {
    int n = 0;
    for (const auto& [key, effect] : ctx.skills_effects.at(state, owner)) {
        if (effect.getEffectId() == id && !effect.isExpired(ctx.roundCount) &&
            effect.valid_id_ == ctx.round_effect_valid_id[owner]) ++n;
    }
    return n;
}

void prepare(Source& game, bool boosted) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 85 && move.accuracy == 100 &&
              !move.must_hit && move.priority == 3 && move.maxPP == 20 && move.carryEffects.empty(),
          "30689 is the whole original move, not a single-clause substitute");
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(hit.size() == 2 && move.effectBranches().size() == 1, "the original 582 crit clause remains assembled after 1164");
    CHECK(hit[0].effect.id == 1164 && EffectFactory::is_clone_audited(hit[0].effect) &&
              !hit[0].effect.args.extra && hit[0].effect.args.owned_int_args == std::vector({kOwner, kFoe}),
          "the native reversal/fallback receives only the original sides");
    CHECK(hit[1].effect.id == 582 && EffectFactory::is_clone_audited(hit[1].effect) &&
              !hit[1].effect.args.extra && hit[1].effect.args.owned_int_args == std::vector({kOwner, kFoe, 2}),
          "the companion exact two-round crit payload was not removed");
    check_native(pet(ctx, kFoe).skills[1], 4, {kSpeed, 100, 2});
    submit(game, kOwner, Action::SelectSkill, 1);
    submit(game, kFoe, boosted ? Action::SelectSkill : Action::Skip, 1);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], boosted ? 2 : 0, "only the original Agility granted a positive stage");
    submit(game, kOwner, Action::Skip);
    submit(game, kFoe, Action::SelectSkill, 0);
    fresh_decision(ctx);
    CHECK(seal(ctx) && ctx.rule_center_.has_round_type(kFoe), "complete 28278 met the real count ward and granted its fallback seal");
    CHECK_EQ(live(ctx, State::BATTLE_ROUND_START, kFoe, 776), 1, "the intact 776 coeffect also registered a real round window");
    const int epoch = ctx.round_effect_valid_id[kFoe], foe_hp = pet(ctx, kFoe).hp(), pp = move.pp;
    submit(game, kOwner, Action::SelectSkill, 0);
    submit(game, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).hp() < foe_hp && ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT,
          "the complete real attack landed despite the opposing attribute-only seal");
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], boosted ? -2 : 0, "only the actual +2 stage reverses");
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch + (boosted ? 0 : 1),
             "the real fallback breaks the existing round windows only if reversal did not land");
    CHECK_EQ(live(ctx, State::BATTLE_ROUND_START, kOwner, 582), 1,
             "the genuine nonlethal move also armed the unchanged crit companion");
}

void follow_up(auto& fight, bool crit, bool switch_foe = false) {
    const auto& ctx = fight.context();
    const int slot = switch_foe ? 1 : ctx.on_stage[kFoe];
    const int before = ctx.seerRobot[kFoe].elfPets[slot].hp(), pp = pet(ctx, kOwner).skills[2].pp;
    submit(fight, kOwner, Action::SelectSkill, 2);
    submit(fight, kFoe, switch_foe ? Action::ChoosePet : Action::Skip, switch_foe ? 1 : 0);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == slot && pet(ctx, kFoe).hp() < before && pet(ctx, kOwner).skills[2].pp == pp - 1,
          "the complete real zero-base attack hit its intended target and spent PP");
    CHECK(ctx.resolvedDamage.attackerId == kOwner && ctx.resolvedDamage.defenderId == kFoe && ctx.resolvedDamage.final > 0,
          "the damage snapshot really belongs to this landed attack");
    CHECK_EQ(ctx.resolvedDamage.isCrit, crit, "the unchanged 582 companion makes real attacks crit only in its original window");
}

void test_reversal() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), unboosted(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    prepare(unboosted, false);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent real reversal and crit arm agree at the parked decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kFoe][kSpeed], -2, "1164 clone materialized the actual reversed positive stage");
    parked.matches(replay, "clone retained the reversed stage, actual damage and companion crit window");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    follow_up(*sibling, true, true);
    CHECK_EQ(other.ability_levels[kFoe][kSpeed], 0, "a fresh replacement did not inherit the previous target's reversal");
    parked.matches(root, "the replacement branch did not change the source");
    parked.matches(replay, "the replacement branch did not change the cloned original target");
    const Checkpoint switched(other);
    for (const bool crit : {true, true, false}) {
        const Checkpoint before(direct.context());
        follow_up(*fork, crit);
        before.matches(direct.context(), "advancing only the replay leaves independent direct play parked");
        parked.matches(root, "direct replay did not advance the original");
        switched.matches(other, "the replacement sibling stayed isolated");
        follow_up(direct, crit);
        Checkpoint(direct.context()).matches(replay, "real HP, stages, PP, buckets, RNG and tape match direct continuation");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_reversal();
}
