// Effect 1048: DB and assembled HIT chain for 37580 are solely [1048:200].
// Its actual SKILL_EFFECT handler writes AMP_EXTRA only against a currently
// abnormal target. Use real 23095 [15:50] to apply Ancient Fear, not a planted
// timer. Compare the same attack draw against a same-stat, unafraid reserve.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 1048;
constexpr int kAttack = 37580;
constexpr int kFearMove = 23095;
constexpr int kFearEffect = 15;
constexpr int kBasic = 10037;
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);
constexpr int kFearAccuracy = 60;
constexpr int kFearChance = 50;
constexpr int kFearRounds = 2;
constexpr int kAmp = 200;
constexpr int kMaxHp = 3500;
constexpr unsigned kSeed = 3u; // Fear hit/attach tickets: 21/47, then 32/40 after two attacks.

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kFearMove, kAttack, kBasic, kBasic, kBasic},
                                           200, 100, kMaxHp);
    const auto target = [](int id) {
        return scenario::make_pet(id, "audit target", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 80, kMaxHp);
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({target(2), target(3), empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carriers(const BattleContext& ctx) {
    const auto& caster = active(ctx, kOwner);
    const auto& fear = caster.skills[0];
    check_native(fear, kFearEffect, {kFearChance});
    CHECK(fear.id == kFearMove && fear.type == SkillType::Attribute && fear.power == 0 &&
              fear.accuracy == kFearAccuracy && !fear.must_hit && fear.effectBranches().size() == 1,
          "retain the real 60%-accuracy Ancient Fear carrier and its separate 50% declaration");
    const auto& skill = caster.skills[1];
    const auto& e = check_native(skill, kEffect, {kAmp});
    CHECK(skill.id == kAttack && skill.type == SkillType::Special && skill.power == 60 && skill.accuracy == 100 &&
              !skill.must_hit && skill.priority == 1 && skill.maxPP == 10 && skill.carryEffects.empty() &&
              skill.effectBranches().size() == 1 && e.left_round == 0 &&
              e.logic == EffectFactory::getInstance().getEffect(kEffect).logic &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "37580 keeps its exact native one-shot [1048:200] and real non-sure-hit accuracy");
    const auto& raw = skill.rawEffectRecords();
    CHECK((raw.size() == 1 && raw.front().effect_id == kEffect && raw.front().args == std::vector{kAmp}),
          "the assembled attack retains the sole original DB effect record");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only original base priority acts at selection");
}

int fear_events(const BattleContext& ctx, std::size_t from, EventType type, int actor) {
    return count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == type && e.actor == actor && e.target == kFoe && e.amount == kFear;
    });
}

int cast_fear(const BattleContext& ctx, auto run_round) {
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const int pp = active(ctx, kOwner).skills[0].pp;
    const int target_hp = active(ctx, kFoe).hp();
    CHECK(!ctx.has_any_active_abnormal_status(kFoe), "Fear setup starts without a live status");
    auto oracle = ctx.rng();
    CHECK(oracle.next() % 100 < kFearAccuracy, "the real Fear skill hits on this seed");
    CHECK(oracle.next() % 100 < kFearChance, "the separate Ancient declaration succeeds on this seed");
    run_round();
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real Fear setup completed a round");
    CHECK_EQ(active(ctx, kOwner).skills[0].pp, pp - 1, "23095 spent one PP");
    CHECK_EQ(active(ctx, kFoe).hp(), target_hp, "Fear setup did not deal damage");
    CHECK_EQ(fear_events(ctx, from, EventType::EVENT_ANOMALY_APPLIED, kOwner), 1, "the original Ancient Fear really landed");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFear), round + kFearRounds, "Fear retains its native two-round timer");
    CHECK(ctx.has_active_abnormal_status(kFoe, kFear), "the next decision still has live Fear");
    CHECK(ctx.rng().state() == oracle.state() && ctx.rng().draw_count() == oracle.draw_count(),
          "the FSM consumed actual accuracy and attachment draws only");
    CHECK_EQ(ctx.ws.damage_add_extra_mul[kOwner][0], 0, "23095 alone never writes the 1048 multiplier");
    return round + kFearRounds;
}

struct Damage { int base; int landed; };

Damage attack(const BattleContext& ctx, bool boosted, auto run_round, int target_slot = -1) {
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const int expected_slot = target_slot < 0 ? ctx.on_stage[kFoe] : target_slot;
    const int hp_before = ctx.seerRobot[kFoe].elfPets[expected_slot].hp();
    const int pp = active(ctx, kOwner).skills[1].pp;
    auto oracle = ctx.rng();
    (void)oracle.next(); // Non-sure-hit 100% accuracy still consumes its ticket.
    (void)oracle.next(); // One red damage variance roll, independent of 1048.
    run_round();
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real 37580 attack completed one round");
    CHECK_EQ(active(ctx, kOwner).skills[1].pp, pp - 1, "the unchanged attack spent one PP");
    CHECK(ctx.rng().state() == oracle.state() && ctx.rng().draw_count() == oracle.draw_count(),
          "real hit and red variance consumed two tickets, no extra 1048 draw");
    const int base = ctx.ws.guard_detect_damage[kFoe];
    CHECK(ctx.ws.guard_detect_happened[kFoe] && base > 0 && ctx.resolvedDamage.isRed &&
              ctx.resolvedDamage.attackerId == kOwner && ctx.resolvedDamage.defenderId == kFoe,
          "the red pipeline recorded the actual pre-amplification damage");
    CHECK_EQ(ctx.resolvedDamage.addPct, 0, "1048 is not generic AMP percentage");
    CHECK_EQ(ctx.ws.damage_add_extra_mul[kOwner][0], boosted ? kAmp : 0, "1048 writes only the live anomaly's extra multiplier");
    const int landed = ctx.resolvedDamage.final;
    CHECK_EQ(landed, base * (100 + (boosted ? kAmp : 0)) / 100, "the real red result used the extra multiplier exactly once");
    CHECK_EQ(ctx.on_stage[kFoe], expected_slot, "settlement used the intended active target");
    CHECK_EQ(active(ctx, kFoe).hp(), hp_before - landed, "the real target lost the exact settled red damage");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE) return false;
        CHECK(e.actor == kOwner && e.target == kFoe && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                  e.amount == landed && e.state == static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE),
              "the sole damage event is actual red, not a separate fixed or percent hit");
        return true;
    }), 1, "one real attack damage event landed");
    return {base, landed};
}

void test_anomaly_amplification() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    Source dry_control(fixture(), kSeed);
    const auto prepare = [](Source& battle) {
        check_carriers(battle.context());
        return cast_fear(battle.context(), [&] {
            submit(battle, kOwner, Action::SelectSkill);
            submit(battle, kFoe, Action::Skip);
        });
    };
    const int end = prepare(mother);
    CHECK_EQ(prepare(direct), end, "direct play reached the same native Fear timer");
    CHECK_EQ(prepare(dry_control), end, "dry control starts from the same real Fear setup and RNG position");
    const auto& root = mother.context();
    const Checkpoint feared(root);
    feared.matches(direct.context(), "same-seed direct decision before amplified attack");
    feared.matches(dry_control.context(), "same-seed dry control before its target switch");

    const auto wet = [](Source& battle) {
        CHECK(battle.context().has_active_abnormal_status(kFoe, kFear), "Fear is still live when the amplified attack is chosen");
        return attack(battle.context(), true, [&] {
            submit(battle, kOwner, Action::SelectSkill, 1);
            submit(battle, kFoe, Action::Skip);
        });
    };
    const auto amplified = wet(mother);
    CHECK_EQ(wet(direct).landed, amplified.landed, "independent seeded boosted attack dealt the same damage");
    const auto dry = attack(dry_control.context(), false, [&] {
        submit(dry_control, kFoe, Action::ChoosePet, 1);
        submit(dry_control, kOwner, Action::SelectSkill, 1);
    }, 1);
    const auto& clean = dry_control.context();
    CHECK(clean.on_stage[kFoe] == 1 && !clean.has_any_active_abnormal_status(kFoe) &&
              clean.seerRobot[kFoe].elfPets[0].hp() == kMaxHp,
          "the actual switch sent in an identical unafraid target before the attack, leaving the old target untouched");
    CHECK_EQ(dry.base, amplified.base, "the identical reserve and seed yield the same pre-amp red damage");
    CHECK_EQ(amplified.landed, 3 * dry.landed, "the live target's status alone triples the actual red damage");
    CHECK(root.rng().state() == dry_control.context().rng().state(), "the boosted and dry trials used the same roll stream");
    CHECK(root.roundCount == end && !root.has_any_active_abnormal_status(kFoe),
          "Fear became inactive at the next decision, but the last attack's workspace is still observable");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same-seed direct FSM reached the parked amplified attack decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.damage_add_extra_mul[kOwner][0], kAmp,
             "1048 clone retained the nonzero AMP_EXTRA input in ws");
    CHECK_EQ(replay.ws.guard_detect_damage[kFoe], amplified.base, "the cloned workspace retains the sampled base damage");
    CHECK_EQ(replay.resolvedDamage.final, amplified.landed, "the cloned workspace retains the actual amplified red damage");
    parked.matches(replay, "the fork starts at the full post-amp decision");

    auto sibling = mother.clone();
    const auto& swapped = sibling->context();
    attack(swapped, false, [&] {
        submit(*sibling, kFoe, Action::ChoosePet, 1);
        submit(*sibling, kOwner, Action::SelectSkill, 1);
    }, 1);
    CHECK_EQ(swapped.on_stage[kFoe], 1, "only the sibling changed its target");
    CHECK_EQ(swapped.seerRobot[kFoe].elfPets[0].hp(), active(root, kFoe).hp(), "the old target retained the earlier boosted hit on the bench");
    parked.matches(root, "the sibling's unamplified attack did not alter the source");
    parked.matches(replay, "the sibling's unamplified attack did not alter the replay fork");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance the independent direct battle");
        parked.matches(root, "fork input left the source decision unchanged");
        CHECK_EQ(root.ws.damage_add_extra_mul[kOwner][0], kAmp, "the parked source never loses its original multiplier");
        switched.matches(swapped, "fork input left the switched sibling parked");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed direct FSM agreed after each input");
        CHECK_EQ(replay.ws.damage_add_extra_mul[kOwner][0], direct.context().ws.damage_add_extra_mul[kOwner][0], "extra inputs agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "actual status timers agree");
    };
    const auto follow_attack = [&](bool boosted) {
        CHECK_EQ(replay.has_any_active_abnormal_status(kFoe), boosted, "the target's status gate has the intended value");
        return attack(replay, boosted, [&] {
            both(kOwner, Action::SelectSkill, 1);
            both(kFoe, Action::Skip);
        });
    };
    const auto from = replay.tape_.samples().size();
    follow_attack(false); // Expired Fear does not amplify the new attack.
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kFear), 0, "natural cleanup cleared the old timer");
    CHECK_EQ(fear_events(replay, from, EventType::EVENT_ANOMALY_EXPIRED, -1), 1, "the old Fear naturally expired once");
    cast_fear(replay, [&] {
        both(kOwner, Action::SelectSkill);
        both(kFoe, Action::Skip);
    });
    follow_attack(true); // The replayed 1048 still works on a newly applied native status.
    CHECK_EQ(replay.roundCount, end + 3, "three completed post-clone rounds matched the direct FSM");
    fresh_decision(direct.context());
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_anomaly_amplification();
}
