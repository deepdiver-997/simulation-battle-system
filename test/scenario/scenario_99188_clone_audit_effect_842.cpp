// 842: full 19525 [842:100]. 20065 gives only Accuracy, so a real same-seed
// Skip control has the same physical inputs and variance. Observe the native
// AMP_EXTRA slot and the landed red, then fork at the true next input decision.
#include "clone_audit_harness.h"

#include <effects/spirit_lifecycle.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kEffect = 842, kMove = 19525, kBoost = 20065, kBasic = 10037, kClear = 11024;
constexpr int kAccuracy = 5, kAmp = 100;
constexpr unsigned kSeed = 1234u;
using AmpSlots = std::array<int, 4>;
using Stages = std::array<int, BattleContext::kAbilityLevelSlotCount>;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit owner", {kMove, kBoost, kBasic, kBasic, kBasic}, 200, 160, 6000);
    const auto reserve = scenario::make_pet(2, "audit owner reserve", {kMove, kBoost, kBasic, kBasic, kBasic}, 180, 160, 6000);
    const auto foe = scenario::make_pet(3, "audit target", {kBoost, kClear, kBasic, kBasic, kBasic}, 100, 100, 7500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}), SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

AmpSlots extra(const BattleContext& ctx, int side = kOwner) {
    AmpSlots slots{};
    std::ranges::copy(ctx.ws.damage_add_extra_mul[side], slots.begin());
    return slots;
}

void check_slots(const BattleContext& ctx, int amount) {
    CHECK((extra(ctx) == AmpSlots{amount,0,0,0} && extra(ctx, kFoe) == AmpSlots{} &&
           ctx.ws.damage_add_pct[kOwner] == 0.0f && ctx.ws.damage_add_flat[kOwner] == 0),
          "842 touches only the first native AMP_EXTRA slot, not the generic additive or flat channels");
}

void check_stages(const BattleContext& ctx, int own_accuracy, int foe_accuracy) {
    for (int side = 0; side < 2; ++side) {
        Stages expected{};
        expected[kAccuracy] = side == kOwner ? own_accuracy : foe_accuracy;
        CHECK(std::ranges::equal(expected, ctx.ability_levels[side]) && std::ranges::equal(expected, ctx.ws.view_levels[side]),
              "only genuine Accuracy can be positive; no physical attack or defense stage change");
    }
}

void check_carrier(const Skills& move) {
    const auto& e = check_native(move, kEffect, {kAmp});
    const auto& select = move.selection_effects();
    CHECK((move.id == kMove && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 95 &&
           move.must_hit && move.critical_strike_rate == 0.0f && move.priority == 0 && move.maxPP == 5 &&
           move.effectBranches().size() == 1 && move.carryEffects.empty() && select.size() == 1 &&
           select[0].registerState == State::BATTLE_FIRST_MOVE_RIGHT && Skills::is_base_priority_effect(select[0].effect) &&
           e.args.owned_int_args == std::vector{kOwner,kFoe,kAmp} && e.args.vec_count == 0 &&
           move.effectBranches().at(SkillExecResult::HIT)[0].registerState == State::BATTLE_FIRST_SKILL_EFFECT),
          "unchanged whole 19525 with genuine must-hit, base critical zero, and only native 842");
}

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot = 0) {
    const int round = game.context().roundCount;
    submit(game, kOwner, own, own_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "actual legal choices advance one round");
}

void prep(Source& game, int buff_side) {
    const auto& ctx = game.context();
    check_carrier(pet(ctx, kOwner).skills[0]);
    check_carrier(ctx.seerRobot[kOwner].elfPets[1].skills[0]);
    for (int side : {kOwner, kFoe}) {
        const auto& buff = pet(ctx, side).skills[side == kOwner ? 1 : 0];
        check_native(buff, 4, {kAccuracy,100,1});
        CHECK(buff.id == kBoost && buff.type == SkillType::Attribute && buff.must_hit, "genuine Accuracy-only buff 20065");
    }
    check_stages(ctx, 0, 0);
    const auto& own = pet(ctx, kOwner).skills[1];
    const auto& foe = pet(ctx, kFoe).skills[0];
    const int own_pp = own.pp, foe_pp = foe.pp;
    const auto rng = cursor(ctx);
    const auto from = ctx.tape_.samples().size();
    turn(game, buff_side == kOwner ? Action::SelectSkill : Action::Skip, 1,
               buff_side == kFoe ? Action::SelectSkill : Action::Skip);
    CHECK(own.pp == own_pp - int(buff_side == kOwner) && foe.pp == foe_pp - int(buff_side == kFoe) && cursor(ctx) == rng,
          "genuine must-hit Attribute boost and 100% native stat effect spend PP without changing the damage RNG cursor");
    CHECK_EQ(count_events(ctx, from, [=](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == buff_side && e.stat_index == kAccuracy &&
               e.level_delta == 1 && e.level_after == 1;
    }), int(buff_side >= 0), "authentic stat event identifies precisely the +1 Accuracy setup");
    check_stages(ctx, int(buff_side == kOwner), int(buff_side == kFoe));
    check_slots(ctx, 0);
}

struct Hit {
    AmpSlots slots;
    int raw;
    int red;
    bool operator==(const Hit&) const = default;
};

void step_to(BattleContext& ctx, State timing) {
    for (int n = 0; ctx.currentState != timing && n < 45; ++n) {
        CHECK(!ctx.need_input() && !ctx.finish_flag, "the current real cast reaches its next handler without any additional input");
        ctx.m_fsm->run(&ctx);
    }
    CHECK(ctx.currentState == timing, "step reached expected original timing " << int(timing));
}

Hit attack(auto& game, int slot, int amp, bool observe = false) {
    auto& ctx = game.context();
    const auto& skill = pet(ctx, kOwner).skills[slot];
    const int pp = skill.pp, hp = pet(ctx, kFoe).hp(), round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    constexpr State cast = State::BATTLE_FIRST_SKILL_EFFECT, damage = State::BATTLE_FIRST_ATTACK_DAMAGE;
    if (observe) {
        // Debug step only observes the real engine. The lease is a normal input
        // pause again before any clone; no view, hit, or chance input is edited.
        ctx.debug_step_mode = true;
        submit(game, kOwner, Action::SelectSkill, slot);
        submit(game, kFoe, Action::Skip);
        step_to(ctx, cast);
        check_slots(ctx, 0);
        CHECK_EQ(pet(ctx, kFoe).hp(), hp, "no red damage before the skill effect");
        step_to(ctx, damage);
        check_slots(ctx, amp);
        CHECK_EQ(pet(ctx, kFoe).hp(), hp, "AMP_EXTRA is written before red damage");
        step_to(ctx, State::BATTLE_FIRST_AFTER_ACTION);
        CHECK(ctx.resolvedDamage.final > 0 && pet(ctx, kFoe).hp() == hp - ctx.resolvedDamage.final,
              "the real damage pipeline applies the red result to HP before AFTER_ACTION");
        ctx.debug_step_mode = false;
        ctx.m_fsm->run(&ctx);
        fresh_decision(ctx);
    } else {
        turn(game, Action::SelectSkill, slot, Action::Skip);
    }
    CHECK(ctx.roundCount == round + 1 && skill.pp == pp - 1 && !ctx.is_second_mover(kOwner) &&
          ctx.ws.attack_credential[kOwner].must_hit && !ctx.ws.attack_credential[kOwner].force_execute && !ctx.resolvedDamage.isCrit,
          "authentic must-hit attack spends PP without a forced execution or crit");
    CHECK_EQ(ctx.rng().draw_count(), draws + 1, "only the real variance draw is consumed, not an accuracy or crit draw");
    check_slots(ctx, amp);  // Just-finished round data, not a timed buff or a future attack's modifier.
    const Hit hit{extra(ctx), ctx.ws.raw_attack_damage[kOwner], hp - pet(ctx, kFoe).hp()};
    CHECK(hit.raw > 0 && ctx.ws.guard_detect_damage[kFoe] == hit.raw && ctx.resolvedDamage.addPct == 0,
          "raw ledger and GUARD_DETECT agree before the extra multiplier; generic additive amplification is absent");
    std::int64_t expected = hit.raw;
    for (const int pct : hit.slots) expected = expected * (100 + pct) / 100;
    CHECK(hit.red == expected && ctx.resolvedDamage.final == hit.red, "real landed HP loss follows the observed AMP_EXTRA fold");
    const auto& landed = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
    CHECK(landed.valid && landed.actor == kOwner && landed.amount == hit.red && landed.kind == int(DamageKind::NORMAL),
          "real per-target landed red ledger matches the actual effect-bearing hit");
    CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == skill.id;
    }), 1, "the original chosen skill executed exactly once");
    CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.target != kFoe) return false;
        CHECK(e.actor == kOwner && e.amount == hit.red && e.damage_kind == int(DamageKind::NORMAL) && e.state == int(damage),
              "the hit tape reports exactly the observed red and no other damage to this target");
        return true;
    }), 1, "only one genuine red segment");
    std::cout << "842: r" << round << " skill " << skill.id << ", AMP_EXTRA " << hit.slots[0]
              << ", raw " << hit.raw << ", landed red " << hit.red << std::endl;
    return hit;
}

struct Exact {
    Checkpoint full;
    nlohmann::json raw;
    explicit Exact(const BattleContext& ctx) : full(ctx) {
        raw["draws"] = ctx.rng().draw_count();
        raw["timers"] = ctx.abnormal_status_end_round;
        raw["damage"] = {ctx.resolvedDamage.attackerId, ctx.resolvedDamage.defenderId, ctx.resolvedDamage.base, ctx.resolvedDamage.final};
        for (int side = 0; side < 2; ++side) {
            raw["side"].push_back({ctx.ability_levels[side], ctx.ws.view_levels[side], extra(ctx, side), ctx.ws.raw_attack_damage[side]});
            for (const auto& h : ctx.last_landed_hit[side]) raw["landed"].push_back({h.valid,h.actor,h.amount,h.kind});
        }
    }
    void matches(const BattleContext& ctx, const char* label) const {
        full.matches(ctx, label);
        CHECK(Exact(ctx).raw == raw, label << ": raw timers, stages, hit ledgers, extra slots and exact RNG draws");
    }
};

void clear_boost(auto& game) {
    const auto& ctx = game.context();
    const auto& clear = pet(ctx, kFoe).skills[1];
    check_native(clear, 33, {});
    CHECK(clear.id == kClear && ctx.ability_levels[kOwner][kAccuracy] == 1, "real 11024 against a real surviving Accuracy boost");
    const int pp = clear.pp, hp = pet(ctx, kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    turn(game, Action::Skip, 0, Action::SelectSkill, 1);
    CHECK(clear.pp == pp - 1 && pet(ctx, kOwner).hp() < hp &&
          count_events(ctx, from, [](const auto& e) { return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == kClear; }) == 1 &&
          count_events(ctx, from, [](const auto& e) { return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kOwner && e.amount == 1; }) == 1,
          "the genuine clear attack landed and removed the sole boost through its original effect");
    check_stages(ctx, 0, 0);
    check_slots(ctx, 0);
}

void test() {
    Source mother(fixture(), kSeed), straight(fixture(), kSeed), skip(fixture(), kSeed), foe_only(fixture(), kSeed);
    prep(mother, kOwner);
    prep(straight, kOwner);
    prep(skip, -1);
    prep(foe_only, kFoe);
    CHECK(cursor(mother.context()) == cursor(skip.context()) && cursor(mother.context()) == cursor(foe_only.context()),
          "real Accuracy buff, opposing buff, and Skip start 19525 at the same natural cursor");
    const auto boosted = attack(mother, 0, kAmp, true);
    const auto independent = attack(straight, 0, kAmp);
    const auto plain = attack(skip, 0, 0, true);
    const auto opposing = attack(foe_only, 0, 0);
    CHECK(boosted == independent && boosted.raw == plain.raw && plain == opposing && boosted.red > plain.red &&
          cursor(mother.context()) == cursor(skip.context()) && cursor(mother.context()) == cursor(foe_only.context()),
          "same variance and physical formula: only the owner's real Accuracy boost gates the extra channel");

    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(straight.context(), "independent real inputs match at the post-hit decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.last_landed_hit[kFoe][0].amount, boosted.red, "already-landed amplified red is exactly copied before any branch input");
    std::cout << "842: authentic amplified-hit decision admitted" << std::endl;
    CHECK(extra(replay) == boosted.slots, "842 clone retained the exact nonzero AMP_EXTRA slot from the authentic red hit");
    parked.matches(replay, "clone preserves the exact outgoing hit and the completed round's genuine modifier");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto from = other.tape_.samples().size();
    turn(*sibling, Action::ChoosePet, 1, Action::Skip);
    CHECK(other.on_stage[kOwner] == 1 && other.round_effect_valid_id[kOwner] != root.round_effect_valid_id[kOwner] &&
          count_events(other, from, [](const auto& e) {
              return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kOwner && e.switch_cause == int(SwitchCause::ACTIVE);
          }) == 1, "real voluntary owner switch reached an identical-stat reserve");
    check_stages(other, 0, 0);
    check_slots(other, 0);
    parked.matches(root, "sibling switch cannot clear the parked source's actual Accuracy or prior hit");
    parked.matches(replay, "sibling switch cannot clear replay's actual Accuracy or prior hit");
    const auto pair_turn = [&](auto advance, const char* label) {
        const Exact before(straight.context());
        const auto result = advance(*fork);
        before.matches(straight.context(), "fork commands cannot advance the independent straight game");
        CHECK(result == advance(straight), "independent genuine continuation produced the same result");
        Exact(straight.context()).matches(replay, label);
        parked.matches(root, "both games leave the original hit and gating stage untouched");
        return result;
    };
    pair_turn([](auto& game) {
        turn(game, Action::Skip, 0, Action::Skip);
        check_stages(game.context(), 1, 0);
        check_slots(game.context(), 0);
        return 0;
    }, "a genuine idle round retains Accuracy, not the previous round's AMP_EXTRA");
    CHECK(cursor(replay) == cursor(other), "idle and voluntary switch consume no extra draws in the fixture");
    check_carrier(pet(other, kOwner).skills[0]);
    const auto switched_hit = attack(*sibling, 0, 0);
    const Exact switched(other);
    const auto repeat = pair_turn([](auto& game) { return attack(game, 0, kAmp); }, "the next actual 19525 restores the channel with the copied stage");
    CHECK(repeat.raw == switched_hit.raw && repeat.red > switched_hit.red && cursor(replay) == cursor(other),
          "identical authentic attack and natural red variance: switched reserve with no boost is not amplified");
    pair_turn([](auto& game) { return attack(game, 2, 0); }, "a different actual plain attack is not amplified despite retained Accuracy");
    pair_turn([](auto& game) { clear_boost(game); return 0; }, "genuine opposing boost-clear removes the enabling condition");
    pair_turn([](auto& game) { return attack(game, 0, 0); }, "real 19525 is unamplified after the boost was cleared");
    switched.matches(other, "later real actions did not change the switch branch's amplified-hit control");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
