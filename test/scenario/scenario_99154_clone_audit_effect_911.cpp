// Effect 911: complete 28089 [911,191,47,843] doubles its real stage
// gain even with only Accuracy positive. Its three companions remain intact.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 28089, kAccuracy = 20103, kClear = 10998, kBasic = 10037;
constexpr int kAccuracySlot = 5;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAccuracy, kBasic, kBasic, kBasic}, 200, 100, 4000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kMove, kAccuracy, kBasic, kBasic, kBasic}, 180, 100, 4000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kClear, kBasic, kBasic, kBasic, kBasic}, 100, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void stages(const BattleContext& ctx, int common, int accuracy) {
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i], i == kAccuracySlot ? accuracy : common,
                 "911 clone materialized the actual doubled-stage result including Accuracy");
    }
}

void cast(auto& fight, int common, int accuracy) {
    const auto& ctx = fight.context();
    const int pp = pet(ctx, kOwner).skills[0].pp;
    submit(fight, kOwner, Action::SelectSkill);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "the genuine complete attribute cast spent PP");
    stages(ctx, common, accuracy);
    CHECK(ctx.rule_center_.has_reflect(kOwner) &&
              ctx.is_immune(kOwner, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT,
                            static_cast<int>(AbnormalStatusId::Paralysis)) &&
              ctx.is_immune(kOwner, ImmunityType::STAT_DROP, State::BATTLE_FIRST_SKILL_EFFECT),
          "authentic 191 and 47 retain their original Modern, reflect and stat-down protection");
    CHECK(std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kOwner), [&](const auto& item) {
        const auto& n = item.second;
        return n.getEffectId() == 843 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
               n.valid_id_ == ctx.round_effect_valid_id[kOwner];
    }), "the original 843 companion still grants its distinct priority window");
}

void prepare(Source& fight, bool boost) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 95 && move.must_hit &&
              move.priority == 0 && hit.size() == 4, "the complete original 28089 carrier has all four native clauses");
    const auto clause = [&](std::size_t i, int id, std::vector<int> args) {
        const auto& e = hit[i].effect;
        CHECK(e.id == id && e.args.owned_int_args == args && !Skills::is_parsed_unit_effect(e) &&
                  !e.args.extra && EffectFactory::is_clone_audited(e), "all original native arguments are retained for " << id);
    };
    clause(0, 911, {kOwner, kFoe, 1});
    clause(1, 191, {kOwner, kFoe, 5});
    clause(2, 47, {kOwner, kFoe, 5});
    clause(3, 843, {kOwner, kFoe, 2, 2});
    check_native(pet(ctx, kOwner).skills[1], 4, {kAccuracySlot, 100, 2});
    check_native(pet(ctx, kFoe).skills[0], 33, {});
    if (boost) {
        submit(fight, kOwner, Action::SelectSkill, 1);
        submit(fight, kFoe, Action::Skip);
        fresh_decision(ctx);
        stages(ctx, 0, 2);
    }
    cast(fight, boost ? 2 : 1, boost ? 4 : 1);
}

void test_boost() {
    Source plain(fixture(), 1234u);
    prepare(plain, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both genuine full casts reached the same doubled gain from real Accuracy alone");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    stages(replay, 2, 4);
    parked.matches(replay, "the cloned stages, original companion windows and tape match");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the alternate branch changed caster");
    stages(other, 0, 0);
    cast(*sibling, 1, 1);
    parked.matches(root, "the alternate caster's ordinary gains cannot reset the original doubles");
    parked.matches(replay, "the alternate caster did not advance the replay");
    const Checkpoint switched(other);

    const auto matched = [&](auto step) {
        const Checkpoint control(direct.context());
        step(*fork);
        control.matches(direct.context(), "replay cannot advance independent direct play");
        parked.matches(root, "new boosts and their clearing do not change the parked original");
        switched.matches(other, "the alternate caster remains independent");
        step(direct);
        Checkpoint(direct.context()).matches(replay, "the real stages, PP, HP, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    matched([](auto& battle) { cast(battle, 4, 6); });
    matched([](auto& battle) {
        const auto& ctx = battle.context();
        const int hp = pet(ctx, kOwner).hp();
        submit(battle, kOwner, Action::Skip);
        submit(battle, kFoe, Action::SelectSkill);
        fresh_decision(ctx);
        stages(ctx, 0, 0);
        CHECK(pet(ctx, kOwner).hp() < hp, "a genuinely landed opposing boost-clear resets the 911 predicate");
    });
    matched([](auto& battle) { cast(battle, 1, 1); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_boost();
}
