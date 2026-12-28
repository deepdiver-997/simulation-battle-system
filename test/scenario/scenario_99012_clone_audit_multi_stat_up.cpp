// Effect 585: SQLite move 23885 (sole [585], args [0,1,2,1,1,0]).
// The DB row and stat_dispel.cpp's 585 codebook distinguish Defense +1
// from Special Attack +2; Attack and Accuracy are unaffected. Clone an
// actual cast's on-stage levels, then replay and independently switch out.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 585;
constexpr int kCharge = 23885;
constexpr int kAttack = 10037;
constexpr int kPoison = static_cast<int>(AbnormalStatusId::Poison);
constexpr int kSpecialAttack = static_cast<int>(NumericalPropertyIndex::SPECIAL_ATTACK);
// Engine order: Attack, Special Attack, Defense, Special Defense, Speed, Accuracy.
constexpr std::array<int, BattleContext::kAbilityLevelSlotCount> kLevels{0, 2, 1, 1, 1, 0};

std::array<SeerRobot, 2> fixture() {
    const auto pet = [](int id, int move, int speed) {
        return scenario::make_pet(id, "audit fixture", {move, kAttack, kAttack, kAttack, kAttack}, speed, 80, 1200);
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({pet(1, kCharge, 200), pet(2, kAttack, 150), empty, empty, empty, empty}),
            SeerRobot({pet(3, kAttack, 100), empty, empty, empty, empty, empty})};
}

void check_levels(const BattleContext& ctx, int casts) {
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat], casts * kLevels[stat], "caster level in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kOwner][stat], casts * kLevels[stat], "caster level view in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kFoe][stat], 0, "opponent level in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kFoe][stat], 0, "opponent level view in slot " << stat);
    }
}

struct AuditCheckpoint {
    Checkpoint checkpoint;
    decltype(BattleContext::abnormal_status_end_round) timers;

    explicit AuditCheckpoint(const BattleContext& ctx)
        : checkpoint(ctx), timers(ctx.abnormal_status_end_round) {}

    void matches(const BattleContext& ctx, const char* label) const {
        checkpoint.matches(ctx, label);
        CHECK(timers == ctx.abnormal_status_end_round, label << ": raw anomaly timers differ");
    }
};

void check_585_bucket(const BattleContext& ctx, bool just_cast) {
    int nodes = 0;
    for (const auto& [timing, sides] : ctx.skills_effects.all()) {
        for (int side = 0; side < 2; ++side) {
            for (const auto& [key, node] : sides[side]) {
                if (node.getEffect()->id != kEffect) continue;
                ++nodes;
                // Decision is one round later, but the next cleanup has not run yet.
                CHECK(timing == State::BATTLE_FIRST_SKILL_EFFECT && side == kOwner && node.owner() == kOwner &&
                          node.scope_ == EffectScope::ON_STAGE && node.isActionOneShot() &&
                          node.getRegisteredRound() == ctx.roundCount - 1 && node.isExpired(ctx.roundCount),
                      "only the expired previous cast can remain; it is not a live round effect");
            }
        }
    }
    CHECK_EQ(nodes, just_cast ? 1 : 0, "585's one-shot node follows ordinary skill bucket cleanup");
    CHECK_EQ(ctx.skills_effects.active_round_count(kOwner), 0, "585 is not counted as a round effect");
    CHECK(ctx.rule_center_.entries().empty(), "585 grants no rule ticket");
}

void test_multi_stat_up() {
    Source mother(fixture(), 1234u);
    auto& ctx = mother.context();
    const auto& charge = ctx.getPet(kOwner).skills[0];
    const auto& branches = charge.effectBranches();
    CHECK(branches.size() == 1 && branches.contains(SkillExecResult::HIT) &&
              branches.at(SkillExecResult::HIT).size() == 1,
          "the DB move has only one HIT clause");
    const auto& node = branches.at(SkillExecResult::HIT).front();
    const auto registered = EffectFactory::getInstance().getEffect(kEffect);
    CHECK(node.effect.id == kEffect && node.effect.logic && node.effect.logic == registered.logic &&
              node.registerState == State::BATTLE_FIRST_SKILL_EFFECT && node.effect.left_round == 0,
          "the registry function is a one-shot SKILL_EFFECT node");

    const int cast_round = ctx.roundCount;
    const int owner_hp = ctx.getPet(kOwner).hp();
    const int foe_hp = ctx.getPet(kFoe).hp();
    const int charge_pp = charge.pp;
    const int owner_attack_pp = ctx.getPet(kOwner).skills[1].pp;
    const int foe_attack_pp = ctx.getPet(kFoe).skills[0].pp;
    check_levels(ctx, 0);
    // A native background status makes timer comparisons non-vacuous without
    // adding a second effect to the carrier, or injecting a callback into it.
    CHECK_EQ(apply_anomaly(&ctx, kOwner, kPoison, 2, kFoe), ApplyAnomalyResult::SUCCESS,
             "fixture applies timed poison before the first cast");
    const auto begin = ctx.tape_.samples().size();
    submit(mother, kOwner, Action::SelectSkill);
    submit(mother, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    check_levels(ctx, 1);
    check_585_bucket(ctx, true);
    CHECK_EQ(charge.pp, charge_pp - 1, "first real cast spent PP");
    CHECK_EQ(ctx.getPet(kFoe).hp(), foe_hp, "the attribute skill itself causes no damage");
    CHECK(ctx.getPet(kOwner).hp() < owner_hp, "the first round left a non-full HP value to clone");
    CHECK_EQ(ctx.roundCount, cast_round + 1, "first cast completed a full round");
    CHECK(ctx.get_abnormal_status_end_round(kOwner, kPoison) == cast_round + 2 &&
              ctx.has_active_abnormal_status(kOwner, kPoison),
          "one poison round remains at the decision to clone");
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        const auto changes = count_events(ctx, begin, [stat](const BattleEvent& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == stat &&
                   e.level_delta == kLevels[stat] && e.level_after == kLevels[stat];
        });
        CHECK_EQ(changes, kLevels[stat] ? 1 : 0, "first cast delta event in slot " << stat);
    }
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED;
    }), 4, "zero parameters must not generate any extra changes");

    const AuditCheckpoint parked(ctx);
    auto fork = mother.clone();
    CHECK_EQ(fork->context().ability_levels[kOwner][kSpecialAttack], 2,
             "clone materialized the nonzero Special Attack stage from 585");
    check_levels(fork->context(), 1);
    check_native(fork->context().getPet(kOwner).skills[0], kEffect, {0, 1, 2, 1, 1, 0});
    parked.matches(fork->context(), "post-585 checkpoint");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling switched");
    check_levels(switched, 0);
    check_585_bucket(switched, false);
    CHECK_EQ(switched.get_abnormal_status_end_round(kOwner, kPoison), 0, "switch clears the old stage's poison");
    CHECK_EQ(switched.seerRobot[kOwner].elfPets[1].hp(), owner_hp, "the new pet did not inherit the poison's HP loss");
    const auto& benched = switched.seerRobot[kOwner].elfPets[0];
    CHECK_EQ(benched.hp(), ctx.getPet(kOwner).hp(), "switch did not damage the benched caster");
    CHECK_EQ(benched.skills[0].pp, charge_pp - 1, "switch retained the benched caster's spent PP");
    parked.matches(ctx, "mother after sibling switch");
    parked.matches(fork->context(), "matching fork after sibling switch");
    const AuditCheckpoint switched_checkpoint(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const AuditCheckpoint before(ctx);
        submit(*fork, side, action, slot);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, action, slot);
        AuditCheckpoint(ctx).matches(fork->context(), "matching direct FSM replay");
        switched_checkpoint.matches(switched, "the parked switch branch is independent of replay");
    };
    const int hp_before_attack = ctx.getPet(kOwner).hp();
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, cast_round + 2, "both branches completed the first replay round");
    check_levels(ctx, 2);
    check_levels(fork->context(), 2);
    check_585_bucket(ctx, true);
    CHECK_EQ(charge.pp, charge_pp - 2, "second real cast spent PP and stacked the 585 levels");
    CHECK_EQ(ctx.getPet(kFoe).skills[0].pp, foe_attack_pp - 2, "opponent spent PP on both attacks");
    CHECK(ctx.getPet(kOwner).hp() < hp_before_attack, "the replay damaged the caster");
    CHECK(!ctx.has_active_abnormal_status(kOwner, kPoison), "poison crossed its expiry boundary");

    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, cast_round + 3, "both branches completed the second replay round");
    check_levels(ctx, 2);
    check_levels(fork->context(), 2);
    check_585_bucket(ctx, false);
    CHECK_EQ(ctx.get_abnormal_status_end_round(kOwner, kPoison), 0, "natural cleanup zeroed the expired timer");
    CHECK_EQ(ctx.getPet(kOwner).skills[1].pp, owner_attack_pp - 1, "caster independently spent attack PP");
    CHECK(ctx.getPet(kFoe).hp() < foe_hp, "the caster's replayed attack damaged the opponent");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_multi_stat_up();
}
