// Effect 1002: preserve the first-use miss and finite, on-stage MOVE_RIGHT
// tick of the full 37222 [1002,942,1960] carrier. 24951 applies real Ancient
// Poison; a faster priority-zero attacker exposes the actual order change.
#include "clone_audit_stored_checkpoint.h"

#include <abnormal-system/abnormal-types.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 37222, kPoisonMove = 24951, kBasic = 10037;
constexpr int kEffect = 1002, kArmedKey = 990100210, kDuration = 999;
constexpr int kPoison = static_cast<int>(AbnormalStatusId::Poison);
constexpr int kMoveSlot = 0, kPoisonSlot = 1, kBasicSlot = 2;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(4622, "audit fixture", {kMove, kPoisonMove, kBasic, kBasic, kBasic}, 50, 120, 9000);
    const auto reserve = scenario::make_pet(1, "audit fixture", {kMove, kPoisonMove, kBasic, kBasic, kBasic}, 60, 120, 9000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 200, 60, 9000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

const auto& clauses(const BattleContext& ctx) {
    return pet(ctx, kOwner).skills[kMoveSlot].effectBranches().at(SkillExecResult::HIT);
}

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) ||
            (node.scope_ == EffectScope::ON_STAGE && node.valid_id_ != ctx.round_effect_valid_id[kOwner])) continue;
        CHECK(!found, "1002 must have at most one live timed node");
        found = &node;
    }
    return found;
}

void check_armed(const BattleContext& ctx, int start) {
    CHECK(battle_int_slot(ctx, kArmedKey) == 1, "1002 clone materialized the original typed int arm flag");
    const auto* node = live_tick(ctx);
    CHECK(node, "1002 clone materialized the live MOVE_RIGHT node");
    const auto& e = *node->getEffect();
    CHECK(node->getTriggerState() == kTiming && node->owner() == kOwner && node->source_id_ == kEffect &&
              node->getRegisteredRound() == start && node->getDurationRounds() == kDuration &&
              node->valid_id_ == ctx.round_effect_valid_id[kOwner] && node->scope_ == EffectScope::ON_STAGE &&
              node->isRoundEffect() && !node->once_ && e.left_round == kDuration,
          "the original 999-round ON_STAGE window and registration metadata stay exact");
    CHECK((e.logic == clauses(ctx)[0].effect.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{1}), "the tagged one-int tick uses the same audited native cast identity");
}

void check_carrier(const BattleContext& ctx) {
    const auto& owner = pet(ctx, kOwner);
    const auto& move = owner.skills[kMoveSlot];
    const auto& foe_move = pet(ctx, kFoe).skills[0];
    const auto& hit = clauses(ctx);
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 160 && move.must_hit &&
              move.priority == 0 && foe_move.id == kBasic && foe_move.must_hit && foe_move.priority == 0 &&
              owner.skills[kBasicSlot].priority == 0 && hit.size() == 3,
          "use full original 37222 and equal-priority deterministic attacks");
    const std::array ids{kEffect, 942, 1960};
    const std::array params{1, 3, 3};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK((e.id == ids[i] && e.args.owned_int_args == std::vector{kOwner, kFoe, params[i]} &&
               !e.args.extra && !Skills::is_parsed_unit_effect(e) && EffectFactory::is_clone_audited(e)),
              "retain authentic native DB clause " << ids[i]);
    }
    CHECK(hit[2].registerState == State::BATTLE_AFTER_DEFEATING_OPPONENT, "1960 keeps its native timing");
    CHECK(owner.skills[kPoisonSlot].id == kPoisonMove, "use the original Ancient Poison carrier");
    check_native(owner.skills[kPoisonSlot], 11, {100});
}

void turn(auto& game, Action owner, Action foe, int owner_slot = 0) {
    const int round = game.context().roundCount;
    submit(game, kOwner, owner, owner_slot);
    submit(game, kFoe, foe);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "both actual inputs advanced just one round");
}

bool poisoned(const BattleContext& ctx) { return ctx.has_active_abnormal_status(kFoe, kPoison); }

void poison(auto& game) {
    const auto& ctx = game.context();
    CHECK(!ctx.has_any_active_abnormal_status(kFoe), "start Ancient Poison from a clean target");
    const auto from = ctx.tape_.samples().size();
    const int pp = pet(ctx, kOwner).skills[kPoisonSlot].pp;
    turn(game, Action::SelectSkill, Action::Skip, kPoisonSlot);
    CHECK(pet(ctx, kOwner).skills[kPoisonSlot].pp == pp - 1 && poisoned(ctx), "24951 actually spent PP and applied Poison");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kPoison;
    }), 1, "real Ancient Poison application event");
}

void duel(auto& game, int owner_slot, bool boosted) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const auto& move = pet(ctx, kOwner).skills[owner_slot];
    const int id = move.id;
    const int pp = move.pp;
    const int foe_pp = pet(ctx, kFoe).skills[0].pp;
    turn(game, Action::SelectSkill, Action::SelectSkill, owner_slot);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).skills[0].pp == foe_pp - 1, "both real skills executed and spent PP");
    CHECK(ctx.ws.preemptive_level[kOwner] == int(boosted) && ctx.ws.preemptive_level[kFoe] == 0 &&
              ctx.is_second_mover(kOwner) != boosted,
          "only an eligible live 1002 tick gives +1 and reverses the actual speed order");
    std::vector<std::pair<int, int>> actions;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type == EventType::EVENT_SKILL_USED) actions.emplace_back(event.actor, event.skill_id);
        }
    }
    const std::pair own{kOwner, id}, foe{kFoe, kBasic};
    CHECK((actions == (boosted ? std::vector{own, foe} : std::vector{foe, own})), "real skill-use tape confirms who moved first");
}

int prepare(Source& game) {
    auto& ctx = game.context();
    check_carrier(ctx);
    poison(game);
    CHECK(!battle_int_slot(ctx, kArmedKey) && !live_tick(ctx), "poison alone did not arm 1002");
    const int arm_round = ctx.roundCount;
    duel(game, kMoveSlot, false);  // First use is already against a poisoned foe, but arms too late.
    const int start = arm_round + 1;  // Original InRounds helper shifts the second mover's start by one.
    check_armed(ctx, start);
    CHECK(!poisoned(ctx), "the initial Ancient Poison naturally elapsed after the first 37222");
    poison(game);
    check_armed(ctx, start);
    return start;
}

void test_priority() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const int start = prepare(mother);
    CHECK_EQ(prepare(direct), start, "same armed round in independent original play");
    const auto& root = mother.context();
    const StoredCheckpoint parked(root);
    parked.matches(direct.context(), "the originals reached the same armed and poisoned decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_armed(replay, start);
    CHECK(poisoned(replay) && replay.abnormal_status_end_round == root.abnormal_status_end_round,
          "1002 clone materialized the actual Ancient Poison and its raw timer");
    parked.matches(replay, "clone preserves the original flag, timed node, HP, PP, RNG and tape");
    const auto matched_turn = [&](auto run, const char* label) {
        const StoredCheckpoint control(direct.context());
        run(*fork);
        check_armed(replay, start);
        parked.matches(root, "advancing the replay cannot modify the parked original");
        control.matches(direct.context(), "advancing the replay cannot modify the independent control");
        run(direct);
        StoredCheckpoint(replay).matches(direct.context(), label);
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "raw status timers agree after every matched round");
    };
    const auto boost = [](auto& game) { duel(game, kMoveSlot, true); };
    matched_turn(boost, "the first boosted 37222 agrees in the replay and direct duel");
    CHECK(!replay.has_any_active_abnormal_status(kFoe), "the actual Poison elapsed in the paired duel");
    matched_turn([](auto& game) { duel(game, kMoveSlot, false); }, "unboosted 37222 after natural Poison expiry agrees");
    matched_turn([](auto& game) { poison(game); }, "a new real 24951 application agrees");
    CHECK(poisoned(replay), "the second boosted use starts with real reapplied Poison");
    matched_turn(boost, "37222 regains the boost after Poison is reapplied, matching the direct duel");
    const StoredCheckpoint replayed(replay);

    auto other = mother.clone();
    CHECK(poisoned(other->context()) && live_tick(other->context()), "different action is tested while both prerequisites are live");
    duel(*other, kBasicSlot, false);
    CHECK(!other->context().has_any_active_abnormal_status(kFoe), "the applied Poison elapsed naturally, not by changing the target");
    check_armed(other->context(), start);
    duel(*other, kMoveSlot, false);
    check_armed(other->context(), start);

    auto switched = mother.clone();
    turn(*switched, Action::ChoosePet, Action::Skip, 1);
    auto& next = switched->context();
    CHECK(next.on_stage[kOwner] == 1 && next.round_effect_valid_id[kOwner] != root.round_effect_valid_id[kOwner] &&
              !live_tick(next) && battle_int_slot(next, kArmedKey) == 1,
          "owner switch invalidates the ON_STAGE node but keeps the original side flag");
    check_carrier(next);
    poison(*switched);
    duel(*switched, kMoveSlot, false);
    CHECK(!live_tick(next) && battle_int_slot(next, kArmedKey) == 1,
          "the unchanged arm flag prevents re-arming after a switch even against actual Poison");
    parked.matches(root, "the alternate skill and owner switch did not change the original branch point");
    replayed.matches(replay, "the alternate skill and switch did not change the completed paired replay");
    replayed.matches(direct.context(), "the alternate skill and switch did not change the independent control");

    auto aging = mother.clone();
    auto& aged = aging->context();
    const int expiry = start + kDuration;
    while (aged.roundCount < expiry - 1) {
        // Discard delivered trace batches during the long idle interval, not gameplay state.
        aged.tape_.clear_delivered();
        turn(*aging, Action::Skip, Action::Skip);
        CHECK(!aged.tape_.overflowed(), "one actual idle round fits in a delivered trace batch");
    }
    check_armed(aged, start);  // Still live on the last of the original 999 rounds.
    poison(*aging);  // Put a real abnormal foe on the exact expiry decision.
    CHECK(aged.roundCount == expiry && !live_tick(aged) && battle_int_slot(aged, kArmedKey) == 1,
          "the exact 999-round window elapsed, leaving the flag armed and the target poisoned");
    duel(*aging, kMoveSlot, false);
    CHECK(!live_tick(aged) && battle_int_slot(aged, kArmedKey) == 1,
          "using the original carrier after natural node expiry neither boosts nor re-arms");
    CHECK(!aged.tape_.overflowed(), "final expiry and attack samples fit in the trace batch");
    parked.matches(root, "aging the clone cannot age or drop the parked source's timed node");
    replayed.matches(replay, "aging another clone did not change the completed paired replay");
    replayed.matches(direct.context(), "aging another clone did not change the independent control");

    const auto timer = std::to_string(static_cast<int>(kTiming)) + "_p0";
    CHECK(std::ranges::any_of(parked.state.at("skillEffects").at(timer).at("effects"), [](const auto& row) {
        return row.at("effectId") == kEffect && row.at("duration") == kDuration && row.at("scope") == 0;
    }), "fullstate exposes the original 1002 round window");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_priority();
}
