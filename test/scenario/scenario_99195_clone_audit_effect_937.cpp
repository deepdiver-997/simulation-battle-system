// 937: complete 19564 [937:50,7,2,2]. Natural success attempts Modern
// Fatigue with the legacy default duration; only a failed roll registers the
// caster-owned NextRounds priority tick. Use actual red/action order, not
// just the assembled selection node, to prove the copied continuation.
#include "clone_audit_harness.h"

#include <effects/spirit_lifecycle.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 937, kCast = 19564;
constexpr int kPlain = 10037, kQuick = 11043, kGrowl = 20002, kWard = 28790;
constexpr int kFatigue = static_cast<int>(AbnormalStatusId::Fatigue);
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr uint64_t kKey = (uint64_t{kEffect} << 32) | kEffect;
constexpr unsigned kSuccessSeed = 1234u, kFallbackSeed = 1236u;
constexpr int kCastSlot = 0, kPlainSlot = 1, kQuickSlot = 0, kWardSlot = 2, kGrowlSlot = 2;

std::array<SeerRobot, 2> fixture() {
    auto own = scenario::make_pet(1, "audit caster", {kCast, kPlain, kGrowl, kPlain, kPlain}, 150, 180, 6000);
    own.skills[kCastSlot] = Skills(kCast);
    // 12-25 包把 19564 基础暴击 0→1/16；本文件的定标模型按 harness 钉零口径统计。
    own.skills[kCastSlot].critical_strike_rate = 0.0f;
    const auto own_reserve = scenario::make_pet(2, "audit caster reserve", {kPlain, kPlain, kGrowl, kPlain, kPlain}, 150, 180, 6000);
    const auto foe = scenario::make_pet(3, "audit target", {kQuick, kPlain, kWard, kPlain, kPlain}, 250, 150, 6500);
    const auto foe_reserve = scenario::make_pet(4, "audit target reserve", {kQuick, kPlain, kWard, kPlain, kPlain}, 250, 150, 6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own, own_reserve, empty, empty, empty, empty}),
            SeerRobot({foe, foe_reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }
int fatigue(const BattleContext& ctx) { return ctx.get_abnormal_status_end_round(kFoe, kFatigue); }

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot) {
    const int round = game.context().roundCount;
    submit(game, kOwner, own, own_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "real inputs complete one round and reach the next decision");
}

void check_selection(const Skills& move, int move_id, int priority) {
    const auto& select = move.selection_effects();
    CHECK(move.id == move_id && move.priority == priority && move.must_hit &&
          move.critical_strike_rate == 0 && Skills(move_id).critical_strike_rate == 6.25f &&
          select.size() == 1 && select[0].registerState == kTiming && Skills::is_base_priority_effect(select[0].effect),
          "each complete DB move retains its own base priority node, separate from the native 937 round node");
}

EffectFn check_cast(const Skills& move) {
    const auto& effect = check_native(move, kEffect, {50, kFatigue, 2, 2});
    check_selection(move, kCast, 0);
    CHECK((move.type == SkillType::Physical && move.power == 150 && move.accuracy == 95 && move.maxPP == 5 &&
           move.effectBranches().size() == 1 && move.carryEffects.empty() && effect.args.vec_count == 0 &&
           effect.args.owned_int_args == std::vector{kOwner,kFoe,50,kFatigue,2,2} &&
           move.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT),
          "unaltered true 19564, with native HIT payload and no tick tag on the cast");
    return effect.logic;
}

const ContinuousEffect* fallback_node(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(kTiming, kOwner);
    const auto it = bucket.find(kKey);
    return it == bucket.end() ? nullptr : &it->second;
}

void check_window(const BattleContext& ctx, int start, EffectFn cast_fn) {
    const auto* node = fallback_node(ctx);
    CHECK(node && ctx.skills_effects.at(kTiming, kFoe).count(kKey) == 0, "exactly the caster's runtime priority bucket owns the actual fallback");
    const auto& e = *node->getEffect();
    CHECK(node->getTriggerState() == kTiming && node->owner() == kOwner && node->source_id_ == kEffect &&
          node->getRegisteredRound() == start && node->getDurationRounds() == 2 &&
          node->valid_id_ == ctx.round_effect_valid_id[kOwner] && node->scope_ == EffectScope::ON_STAGE &&
          node->isRoundEffect() && !node->isActionOneShot() && !node->once_ && node->kind_ == EffectKind::GENERIC &&
          !node->isExpired(start) && !node->isExpired(start + 1) && node->isExpired(start + 2),
          "original NextRounds start, two-round life, source, owner, stage epoch, scope and repetition");
    CHECK((e.id == kEffect && e.owner == kOwner && e.priority == 0 && e.left_round == 2 &&
           e.logic == cast_fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner,kFoe,2} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{3}),
          "distinct owned tick phase with the unchanged three-int payload and original audited cast identity");
}

struct Draws final : ChanceResolver {
    std::vector<ChancePick> picks;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "native probability is observed, not forced");
        return 0;
    }
    void record_sample(const ChancePoint& p, int outcome) override { picks.push_back({p, outcome}); }
};

struct Cast {
    int round, end, red;
    EffectFn fn;
    bool operator==(const Cast&) const = default;
};

Cast cast(Source& game, bool rolled_success, bool warded = false) {
    auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[kCastSlot];
    const auto fn = check_cast(move);
    const int round = ctx.roundCount, start_pp = move.pp, hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    CHECK(!fallback_node(ctx) && fatigue(ctx) == 0 && !ctx.binary_chance_replay, "no prior 937 state or replay frame");
    Draws draws;
    ctx.binary_chance_replay.emplace().weighted_resolver = &draws;
    turn(game, Action::SelectSkill, kCastSlot, Action::Skip, 0);
    const auto classified = ctx.binary_chance_replay->classified_draws;
    const auto sampled = ctx.binary_chance_replay->sampled_draws;
    ctx.binary_chance_replay.reset();
    CHECK(draws.picks.size() == 1 && classified == 1 && sampled == 1 && ctx.rng().draw_count() == rng.second + 2,
          "only one native gate draw and one classic red variance draw are consumed");
    const auto& [point, outcome] = draws.picks.front();
    const bool second = ctx.is_second_mover(kOwner);
    const auto effect_timing = second ? State::BATTLE_SECOND_SKILL_EFFECT : State::BATTLE_FIRST_SKILL_EFFECT;
    const auto red_timing = second ? State::BATTLE_SECOND_ATTACK_DAMAGE : State::BATTLE_FIRST_ATTACK_DAMAGE;
    CHECK((point.kind == ChanceSiteKind::NativeSkill && point.rule_id == kEffect && point.subsite_id == 0 &&
           point.actor == kOwner && point.target == kFoe && point.round == round && point.state == effect_timing &&
           point.percent == 50 && point.draw == ChanceDraw::LegacyModulo && !point.range &&
           point.options == std::vector<ChanceOption>{{1,50},{0,50}} && outcome == int(rolled_success)),
          "the fixed seed took the expected natural half-chance branch at the real skill-effect timing");
    const int red = hp - pet(ctx, kFoe).hp();
    CHECK(move.pp == start_pp - 1 && ctx.ws.attack_credential[kOwner].must_hit &&
          !ctx.ws.attack_credential[kOwner].force_execute && !ctx.resolvedDamage.isCrit && red > 0 &&
          ctx.ws.raw_attack_damage[kOwner] == red && ctx.resolvedDamage.final == red,
          "true must-hit carrier spends one PP and deals genuine normal red, including in the ward case");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.state == int(red_timing) && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }), 1, "actual red follows the gate at the original damage timing");
    const auto anomaly_event = [&](EventType type) {
        int seen = 0;
        for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
            const auto& s = ctx.tape_.samples()[i];
            for (const auto& e : s.events) {
                if (e.type != type || e.target != kFoe || e.amount != kFatigue) continue;
                CHECK(e.actor == kOwner && s.state == int(effect_timing) && s.hp[kFoe] == hp,
                      "the real Fatigue application or immunity event occurs before red");
                ++seen;
            }
        }
        return seen;
    };
    const bool applied = rolled_success && !warded;
    CHECK_EQ(anomaly_event(EventType::EVENT_ANOMALY_APPLIED), int(applied), "only the unwarded successful attempt applies Fatigue");
    CHECK_EQ(anomaly_event(EventType::EVENT_ANOMALY_IMMUNED), int(warded), "actual ward blocks a successful attempt rather than manufacturing a failure roll");
    const int end = fatigue(ctx);
    CHECK(end == (applied ? round + 2 : 0) && ctx.has_active_abnormal_status(kFoe, kFatigue) == applied &&
          !ctx.has_active_abnormal_status(kOwner, kFatigue), "legacy -1 means raw exclusive end cast round + 2 in this engine, not two future ticks");
    CHECK_EQ(ctx.ws.preemptive_level[kFoe], 0, "the NextRounds fallback never changes this cast's already-settled priority");
    if (rolled_success) CHECK(!fallback_node(ctx), "success returns after attempting Fatigue, even when actually immune");
    else check_window(ctx, round + 1, fn);
    std::cout << "937: cast r" << round << ", natural gate " << outcome << ", raw Fatigue end " << end
              << ", ward blocked " << warded << ", fallback start " << (rolled_success ? 0 : round + 1)
              << ", red " << red << std::endl;
    return {round, end, red, fn};
}

struct Exact {
    Checkpoint full;
    nlohmann::json raw;
    explicit Exact(const BattleContext& ctx) : full(ctx) {
        raw["draws"] = ctx.rng().draw_count();
        raw["timers"] = ctx.abnormal_status_end_round;
        raw["order"] = {int(ctx.ws.preemptive_right), ctx.ws.preemptive_level[0], ctx.ws.preemptive_level[1]};
        for (int side = 0; side < 2; ++side) {
            raw["side"].push_back({ctx.on_stage[side], ctx.ability_levels[side], ctx.ws.view_levels[side], ctx.round_effect_valid_id[side]});
            for (const auto& p : ctx.seerRobot[side].elfPets) {
                auto slots = nlohmann::json::array();
                for (const auto& skill : p.skills) slots.push_back(skill.pp);
                raw["roster"].push_back({p.hp(), std::move(slots)});
            }
        }
    }
    void matches(const BattleContext& ctx, const char* label) const {
        full.matches(ctx, label);
        CHECK(Exact(ctx).raw == raw, label << ": raw stage epochs, timers, HP/PP, draw count and priority workspace");
    }
};

std::array<int, 2> duel(auto& game, bool quick, bool suppressed) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx, kOwner).skills[kPlainSlot];
    const int opp_slot = quick ? kQuickSlot : kPlainSlot;
    const auto& opp = pet(ctx, kFoe).skills[opp_slot];
    check_selection(own, kPlain, 0);
    check_selection(opp, quick ? kQuick : kPlain, int(quick));
    CHECK(own.effectBranches().empty() && opp.effectBranches().empty(), "only the native DB priorities and real fallback can change these two probes' order");
    const int own_pp = own.pp, opp_pp = opp.pp, round = ctx.roundCount;
    const std::array hp{pet(ctx, kOwner).hp(), pet(ctx, kFoe).hp()};
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    turn(game, Action::SelectSkill, kPlainSlot, Action::SelectSkill, opp_slot);
    std::cout << "937: duel r" << round << ", foe pet " << ctx.on_stage[kFoe] << ", DB priority " << opp.priority
              << ", workspace " << ctx.ws.preemptive_level[kOwner] << ':' << ctx.ws.preemptive_level[kFoe]
              << ", first " << int(ctx.is_second_mover(kOwner)) << std::endl;
    if (quick && suppressed) {
        CHECK_EQ(ctx.ws.preemptive_level[kFoe], -1, "MUT937: copied runtime tick changes the real +1 attack to -1");
    }
    CHECK(ctx.ws.preemptive_level[kOwner] == 0 && ctx.ws.preemptive_level[kFoe] == int(quick) - 2 * int(suppressed),
          "the real MOVE_RIGHT handler combines the base selection node and a live runtime -2 only in its window");
    const auto& foe_bucket = ctx.skills_effects.at(kTiming, kFoe);
    const auto base = foe_bucket.find(uint64_t(opp.id) << 32);
    CHECK((base != foe_bucket.end() && base->second.source_id_ == opp.id &&
           Skills::is_base_priority_effect(*base->second.getEffect()) &&
           base->second.getEffect()->args.owned_int_args == std::vector{kFoe,kOwner,int(quick)}),
          "the selected opponent's base-priority record is present under its own skill key, not the caster's 937 continuation key");
    const int first = suppressed ? kOwner : kFoe;
    CHECK(ctx.is_second_mover(1 - first) && !ctx.is_second_mover(first) && own.pp == own_pp - 1 && opp.pp == opp_pp - 1 &&
          ctx.rng().draw_count() == draws + 2, "both legal attacks spend PP and use only their red variance; normal-priority ties favor the faster foe");
    std::array<int, 2> red{};
    std::vector<int> used, landed;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.type == EventType::EVENT_SKILL_USED) {
                CHECK((e.actor == kOwner && e.skill_id == own.id) || (e.actor == kFoe && e.skill_id == opp.id),
                      "the real selected skill ran, not a Skip or replacement");
                used.push_back(e.actor);
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE) {
                const auto timing = landed.empty() ? State::BATTLE_FIRST_ATTACK_DAMAGE : State::BATTLE_SECOND_ATTACK_DAMAGE;
                CHECK(sample.state == int(timing) && e.state == sample.state && e.target == 1 - e.actor &&
                      e.damage_kind == int(DamageKind::NORMAL) && e.amount > 0,
                      "two genuine red attacks hit at the actual first and second damage timings");
                landed.push_back(e.actor);
                red[e.actor] += e.amount;
            }
        }
    }
    CHECK((used == std::vector{first,1-first} && landed == used && hp[kFoe] - pet(ctx, kFoe).hp() == red[kOwner] &&
           hp[kOwner] - pet(ctx, kOwner).hp() == red[kFoe]), "real action and red order agree with the workspace and HP deltas");
    return red;
}

void switch_pet(auto& game, int side) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    const int epoch = ctx.round_effect_valid_id[side];
    turn(game, side == kOwner ? Action::ChoosePet : Action::Skip, 1,
               side == kFoe ? Action::ChoosePet : Action::Skip, 1);
    CHECK(ctx.on_stage[side] == 1 && epoch != ctx.round_effect_valid_id[side] && cursor(ctx) == rng,
          "a real voluntary switch changes only its own stage epoch and spends no RNG");
    CHECK_EQ(count_events(ctx, from, [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_ENTER_STAGE && e.actor == side && e.switch_cause == int(SwitchCause::ACTIVE);
    }), 1, "a genuine voluntary entry was emitted");
}

void test_fallback() {
    Source mother(fixture(), kFallbackSeed), direct(fixture(), kFallbackSeed),
           direct_owner_switch(fixture(), kFallbackSeed), direct_target_switch(fixture(), kFallbackSeed);
    const auto opening = cast(mother, false);
    CHECK(cast(direct, false) == opening && cast(direct_owner_switch, false) == opening &&
          cast(direct_target_switch, false) == opening, "all independent games naturally produce the same fallback opening");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "independent play reached the same nondefault fallback window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, opening.round + 1, opening.fn);
    parked.matches(replay, "clone has the exact real fallback metadata and battle state");
    std::cout << "937: genuine failed-roll NextRounds decision admitted" << std::endl;

    auto owner_switch = mother.clone();
    switch_pet(*owner_switch, kOwner);
    switch_pet(direct_owner_switch, kOwner);
    const auto& switched = owner_switch->context();
    CHECK(!fallback_node(switched) || fallback_node(switched)->valid_id_ != switched.round_effect_valid_id[kOwner],
          "only switching the caster invalidates the caster-owned window");
    CHECK(duel(*owner_switch, true, false) == duel(direct_owner_switch, true, false), "real owner switch restores +1 and actual foe-first order one round early");
    Exact(direct_owner_switch.context()).matches(switched, "owner-switch clone agrees with the independent owner-switch input path");
    const Exact owner_parked(switched);

    auto target_switch = mother.clone();
    switch_pet(*target_switch, kFoe);
    switch_pet(direct_target_switch, kFoe);
    check_window(target_switch->context(), opening.round + 1, opening.fn);
    CHECK(duel(*target_switch, true, true) == duel(direct_target_switch, true, true), "target switch alone leaves this caster-bound side penalty live against the reserve");
    Exact(direct_target_switch.context()).matches(target_switch->context(), "target-switch clone agrees with independently switched target");
    parked.matches(root, "neither switch changes the source decision");
    parked.matches(replay, "neither switch changes the still-parked replay decision");
    const Exact target_parked(target_switch->context());

    for (int i = 0; i < 3; ++i) {
        const bool active = i < 2;
        const Exact before(direct.context());
        const auto red = duel(*fork, true, active);
        before.matches(direct.context(), "replay inputs leave straight play parked");
        CHECK(red == duel(direct, true, active), "independent same-seed +1 probes match actual red under each order");
        Exact(direct.context()).matches(replay, "genuine +1 probes match across both ticks and natural expiry");
        parked.matches(root, "continuation cannot expire the original decision's runtime node");
        owner_parked.matches(switched, "the owner-switch outcome remains independent");
        target_parked.matches(target_switch->context(), "the target-switch outcome remains independent");
        if (i == 0) check_window(replay, opening.round + 1, opening.fn);
        if (i == 2) CHECK(!fallback_node(replay), "the expired runtime record is physically removed by ordinary cleanup");
    }

    // Use a separate plain-only lane: the engine can retain earlier per-skill
    // base-priority records, so changing from 11043 to 10037 need not make the
    // resulting workspace a pure speed probe.
    auto speed_probe = mother.clone();
    Source direct_speed(fixture(), kFallbackSeed);
    CHECK(cast(direct_speed, false) == opening, "the independent speed control has the same authentic fallback opening");
    parked.matches(direct_speed.context(), "speed control starts at the same true decision");
    const Exact quick_finished(replay);
    for (bool active : {true, true, false}) {
        CHECK(duel(*speed_probe, false, active) == duel(direct_speed, false, active),
              "plain-only branch observes -2 in the window, then 0 and true faster-foe order at expiry");
        Exact(direct_speed.context()).matches(speed_probe->context(), "plain speed probes agree with independent same-seed play");
        quick_finished.matches(replay, "plain probes cannot alter the completed +1 branch");
        parked.matches(root, "the speed control cannot mutate the original window");
    }
}

void fatigue_probe(auto& game, bool blocked) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kFoe).skills[kQuickSlot];
    const int round = ctx.roundCount, pp = move.pp, hp = pet(ctx, kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    turn(game, Action::Skip, 0, Action::SelectSkill, kQuickSlot);
    const int red = hp - pet(ctx, kOwner).hp();
    std::cout << "937: Fatigue probe r" << round << ", foe pet " << ctx.on_stage[kFoe]
              << ", PP spent " << pp - move.pp << ", red " << red << ", raw end after turn " << fatigue(ctx) << std::endl;
    CHECK(move.pp == pp - int(!blocked) && (blocked ? red == 0 : red > 0) &&
          ctx.rng().draw_count() == draws + int(!blocked), "real Fatigue stops PP spend and damage until the original boundary");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == move.id;
    }), int(!blocked), "actual skill use resumes after expiry or real switch");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
               e.amount == red && e.damage_kind == int(DamageKind::NORMAL);
    }), int(!blocked), "real red confirms the controlled or restored action");
}

void test_success() {
    Source mother(fixture(), kSuccessSeed), direct(fixture(), kSuccessSeed), switch_direct(fixture(), kSuccessSeed);
    const auto opening = cast(mother, true);
    CHECK(cast(direct, true) == opening && cast(switch_direct, true) == opening, "natural success produces the same recorded Fatigue end and red independently");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "same-seed direct play reached the actual active Fatigue");
    auto fork = mother.clone();
    auto changed_target = mother.clone();
    const auto& replay = fork->context();
    CHECK(fatigue(replay) == opening.end && replay.has_active_abnormal_status(kFoe, kFatigue) && !fallback_node(replay),
          "legal successful clone materializes the true raw Fatigue timer but no fallback");
    parked.matches(replay, "cloned Fatigue decision matches full recorded state");
    switch_pet(*changed_target, kFoe);
    switch_pet(switch_direct, kFoe);
    CHECK(fatigue(changed_target->context()) == 0, "real switched reserve does not inherit Fatigue");
    fatigue_probe(*changed_target, false);
    fatigue_probe(switch_direct, false);
    Exact(switch_direct.context()).matches(changed_target->context(), "same-seed switch control genuinely uses the reserve attack");
    const Exact switched(changed_target->context());
    parked.matches(replay, "the independent reserve action did not alter the original Fatigue clone");
    const auto from = replay.tape_.samples().size();
    for (bool blocked : {true, false}) {
        CHECK_EQ(replay.has_active_abnormal_status(kFoe, kFatigue), blocked, "legacy timer covers exactly one future action in this fixture");
        fatigue_probe(*fork, blocked);
        fatigue_probe(direct, blocked);
        Exact(direct.context()).matches(replay, "copied and independently applied Fatigue block and expire identically");
        parked.matches(root, "Fatigue continuation cannot advance the parked source");
        switched.matches(changed_target->context(), "Fatigue continuation cannot change the switch branch");
    }
    CHECK_EQ(fatigue(replay), 0, "natural expiry clears the raw Fatigue timer");
    CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_EXPIRED && e.target == kFoe && e.amount == kFatigue;
    }), 1, "exactly one natural Fatigue expiry is delivered on replay");
}

const RuleTicket* ward_ticket(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.immunity_alias == 1221 && t.source_owner == kFoe && !ctx.rule_center_.is_expired(t, ctx.roundCount)) return &t;
    }
    return nullptr;
}

void test_ward() {
    // Growl is 100 accuracy but not must-hit. Keep its genuine accuracy draw;
    // this seed naturally passes the 937 gate after that one setup draw.
    Source guarded(fixture(), 1235u), unguarded(fixture(), 1235u);
    const auto& ctx = guarded.context();
    const auto& plain = unguarded.context();
    const auto& growl = pet(ctx, kOwner).skills[kGrowlSlot];
    check_native(growl, 5, {0,100,-1});
    CHECK(growl.id == kGrowl && !growl.must_hit && growl.accuracy == 100, "unchanged real Growl has a genuine accuracy check");
    check_native(pet(ctx, kFoe).skills[kWardSlot], 1221, {1});
    const auto draws = ctx.rng().draw_count();
    turn(guarded, Action::SelectSkill, kGrowlSlot, Action::Skip, 0);
    turn(unguarded, Action::SelectSkill, kGrowlSlot, Action::Skip, 0);
    CHECK(ctx.ability_levels[kFoe][0] == -1 && plain.ability_levels[kFoe][0] == -1 && ctx.rng().draw_count() == draws + 1,
          "real Growl supplies the reversal condition and consumes its real draw");
    const auto rng = cursor(ctx);
    turn(guarded, Action::Skip, 0, Action::SelectSkill, kWardSlot);
    turn(unguarded, Action::Skip, 0, Action::Skip, 0);
    const auto* ticket = ward_ticket(ctx);
    CHECK(ctx.ability_levels[kFoe][0] == 1 && cursor(ctx) == rng && cursor(plain) == rng && ticket && ticket->target == kFoe &&
          ticket->category == RuleCategory::IMMUNE && ticket->subtype == int(ImmunityType::ANOMALY) &&
          ticket->tier == int(ImmunityTier::Modern) && ticket->remaining_counts == 1 && ticket->remaining_rounds == 0 && !ward_ticket(plain),
          "only the complete 28790 reversed stages and armed a genuine one-use Modern ward at the same natural gate cursor");
    const auto blocked = cast(guarded, true, true);
    const auto applied = cast(unguarded, true);
    CHECK(!ward_ticket(ctx) && blocked.red == applied.red && cursor(ctx) == cursor(plain),
          "same natural successful roll and red: only the real ward prevented the timer, and the attempt consumed it without fallback");
    duel(guarded, true, false);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_fallback();
    test_success();
    test_ward();
}
