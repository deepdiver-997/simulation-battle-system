// Effect 10: real DB move 19761, sole [10:50], raw accuracy 95 and inherent
// sure-hit. The Ancient attach declaration rolls once; normal attack damage
// rolls separately. Clone the resulting live timer and replay through expiry.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 10;
constexpr int kMove = 19761;
constexpr int kBasic = 10037;
constexpr int kStatus = static_cast<int>(AbnormalStatusId::Paralysis);
constexpr int kChance = 50;
constexpr int kAccuracy = 95;
constexpr int kDuration = 2;
constexpr int kMaxHp = 1600;
constexpr unsigned kSuccessSeed = 1234u; // First ticket % 100 is 38, second is 52.
constexpr unsigned kFailSeed = 14u;      // First ticket % 100 is 98 (even above raw accuracy).

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 80, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit target", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 80, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 80, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Physical && skill.power == 150 &&
              skill.accuracy == kAccuracy && skill.must_hit && skill.priority == 0 && skill.maxPP == 5,
          "retain the original DB carrier and its inherent sure-hit, not a synthetic accuracy override");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "there are no companion effects outside the HIT clause except base priority");
    const auto& effect = check_native(skill, kEffect, {kChance});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              effect.logic == EffectFactory::getInstance().getEffect(kEffect).logic &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the exact DB payload runs through the native one-shot Ancient wrapper");
}

int status_events(const BattleContext& ctx, std::size_t from, EventType type, int actor, int target) {
    return count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == type && e.actor == actor && e.target == target && e.amount == kStatus;
    });
}

int basic_uses(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == kBasic;
    });
}

void check_timer(const BattleContext& ctx, int end) {
    CHECK_EQ(ctx.abnormal_status_end_round[kFoe][kStatus], end, "target's raw paralysis end round");
    CHECK_EQ(ctx.abnormal_status_end_round[kOwner][kStatus], 0, "Ancient paralysis was not reflected");
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kStatus), end > ctx.roundCount,
             "paralysis is live strictly before the recorded end round");
}

int cast_paralysis(Source& battle, bool expect_attach) {
    auto& ctx = battle.context();
    const auto& skill = ctx.getPet(kOwner).skills[0];
    check_carrier(skill);
    const int pp = skill.pp;
    const int hp_before = ctx.getPet(kFoe).hp();
    const int start = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    const auto legacy_state = sbs_rand_state();
    auto oracle = ctx.rng();
    const int attach_ticket = oracle.next() % 100;
    const int variance_ticket = oracle.next();
    CHECK_EQ(attach_ticket < kChance, expect_attach, "seed selects the intended 50% declaration outcome");
    CHECK_EQ(variance_ticket % 100 < kChance, !expect_attach,
             "the second draw would give the opposite result if it were wrongly used for attachment");
    if (!expect_attach) CHECK(attach_ticket >= kAccuracy, "the failed attach seed would also fail a non-sure-hit 95% accuracy check");

    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, start + 1, "the real cast reached the next decision");
    CHECK_EQ(skill.pp, pp - 1, "the real attack spent one PP on either declaration outcome");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount > 0;
    }), 1, "the sure-hit attack lands even when the declared attach roll fails");
    CHECK(ctx.getPet(kFoe).hp() < hp_before, "the target actually lost HP from the attack");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_ATTACH_LOW_CHANCE && e.actor == kOwner && e.target == kFoe &&
               e.amount == kChance && e.chance_source == static_cast<int>(ChanceSource::Skill) &&
               e.state == static_cast<int>(State::BATTLE_FIRST_SKILL_EFFECT);
    }), 1, "the skill submits exactly one 50% Ancient attach declaration regardless of its outcome");
    CHECK_EQ(ctx.rng().draw_count(), oracle.draw_count(), "only attach and red variance consume draws; no accuracy, crit or duration roll");
    CHECK_EQ(ctx.rng().state(), oracle.state(), "both draws came from this battle's actual stream");
    CHECK_EQ(sbs_rand_state(), legacy_state, "the compatibility RNG was not used");
    CHECK_EQ(status_events(ctx, from, EventType::EVENT_ANOMALY_APPLIED, kOwner, kFoe), expect_attach ? 1 : 0,
             "only the successful declaration writes one paralysis on the target");
    const int end = expect_attach ? start + kDuration : 0;
    check_timer(ctx, end);
    return end;
}

void test_paralysis() {
    Source failed(fixture(), kFailSeed);
    cast_paralysis(failed, false);

    Source mother(fixture(), kSuccessSeed);
    Source direct(fixture(), kSuccessSeed);
    const int end = cast_paralysis(mother, true);
    CHECK_EQ(cast_paralysis(direct, true), end, "same-seed direct play reached the live timer without cloning");
    const auto& root = mother.context();
    const auto source_timers = root.abnormal_status_end_round;
    const auto source_draws = root.rng().draw_count();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent post-paralysis decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kStatus], end,
             "10 clone retained the exact Ancient paralysis end round");
    check_timer(replay, end);
    const Checkpoint cloned(replay);
    const auto& visible = cloned.state.at("player1").at("party").at(replay.on_stage[kFoe]).at("abnormalStates");
    CHECK(visible.size() == 1 && visible.at(0).at("id") == kStatus &&
              visible.at(0).at("remaining") == end - replay.roundCount,
          "fullstate reports the cloned paralysis and its remaining time");
    parked.matches(replay, "clone retains the full active-paralysis decision");

    auto sibling = mother.clone();
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    submit(*sibling, kOwner, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kFoe], 1, "only the sibling switched out the paralyzed target");
    check_timer(swapped, 0);
    parked.matches(root, "sibling's switch did not clear the source timer");
    parked.matches(replay, "sibling's switch did not clear the replay timer");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork submit never advances the independent FSM");
        parked.matches(root, "fork submit never advances the parked mother");
        CHECK(root.abnormal_status_end_round == source_timers && root.rng().draw_count() == source_draws,
              "the source retains its raw timers and draw count while other branches proceed");
        switched.matches(swapped, "fork submit leaves the switched sibling alone");
        submit(direct, side, action);
        const auto& actual = direct.context();
        Checkpoint(actual).matches(replay, "same-seed inputs match during paralysis and after expiry");
        CHECK(replay.abnormal_status_end_round == actual.abnormal_status_end_round, "all exact timer slots match direct play");
        CHECK_EQ(replay.rng().draw_count(), actual.rng().draw_count(), "the two live RNG draw counts agree");
    };

    const int pp = replay.seerRobot[kFoe].elfPets[0].skills[0].pp;
    const int owner_hp = replay.seerRobot[kOwner].elfPets[0].hp();
    const auto from = replay.tape_.samples().size();
    const auto untouched = replay.rng();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, end, "the first replay reached the exact expiry boundary");
    CHECK(!replay.has_active_abnormal_status(kFoe, kStatus), "the timer is now inactive");
    CHECK_EQ(basic_uses(replay, from), 0, "active paralysis stopped the selected attack");
    CHECK_EQ(replay.seerRobot[kFoe].elfPets[0].skills[0].pp, pp, "the blocked action spent no PP");
    CHECK_EQ(replay.seerRobot[kOwner].elfPets[0].hp(), owner_hp, "the blocked target dealt no damage");
    CHECK(replay.rng().draw_count() == untouched.draw_count() && replay.rng().state() == untouched.state(),
          "the blocked attack consumed no RNG");

    const auto after_block = replay.tape_.samples().size();
    auto recovered_rng = replay.rng();
    (void)recovered_rng.next(); // One red variance draw for the sure-hit basic attack.
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    fresh_decision(direct.context());
    CHECK_EQ(replay.roundCount, end + 1, "two complete post-fork rounds matched independent direct play");
    CHECK_EQ(basic_uses(replay, after_block), 1, "at expiry the target can execute its original attack");
    CHECK_EQ(replay.seerRobot[kFoe].elfPets[0].skills[0].pp, pp - 1, "the recovered action paid PP");
    CHECK(replay.seerRobot[kOwner].elfPets[0].hp() < owner_hp, "the recovered action dealt real damage");
    CHECK(replay.rng().draw_count() == recovered_rng.draw_count() && replay.rng().state() == recovered_rng.state(),
          "the recovered attack consumed only its damage variance draw");
    check_timer(replay, 0);
    CHECK_EQ(status_events(replay, from, EventType::EVENT_ANOMALY_EXPIRED, -1, kFoe), 1,
             "natural expiry cleared the slot and emitted one event");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_paralysis();
}
