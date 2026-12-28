// Core-only regression: synthetic pets and callbacks, no database or production plugins.
#include <effects/continuousEffect.h>
#include <entities/elf-pet.h>
#include <fsm/battleContext.h>
#include <fsm/battleFsm.h>
#include <fsm/battle_clone.h>
#include <fsm/iControlBlock.h>
#include <primitives/battle_primitives.h>

#include <any>
#include <array>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Policy = DefeatReactionPolicy;
using Action = BattleFsm::ActionType;
using BranchAction = BattleCloneAction;
constexpr State kDecision = State::OPERATION_CHOOSE_SKILL_MEDICAMENT;
constexpr State kRoundStart = State::BATTLE_ROUND_START;
constexpr std::array kTimings{State::BATTLE_DEFEAT_STATUS, State::BATTLE_AFTER_DEFEATED};
constexpr int kTimed = 991000;
constexpr int kWatch = 991010;
constexpr int kFixtureEffect = 991020;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

ElfPet pet(int id) {
    const Skills blank(Skills::EmptyPetTag{});
    numerical_properties stats{};
    stats[NumericalPropertyIndex::HP] = id < 0 ? 0 : 500;
    stats[NumericalPropertyIndex::SPEED] = 100 + id % 10;
    return ElfPet(id, "death reaction fixture", {0, 0}, Gender::NONE, {}, {}, stats,
                  stats[NumericalPropertyIndex::HP], 0, false, {blank, blank, blank, blank, blank});
}

class SourceBattle {
    struct Control final : IControlBlock, BattleCloneControl {
        const BattleContext* source = nullptr;
        const BattleFsm* engine = nullptr;
        std::string error;
        bool clone_source_certified(const BattleContext& ctx, const BattleFsm& fsm) const noexcept override {
            return source == &ctx && engine == &fsm;
        }
        void wait_for_input(BattleContext*) override {}
        void async_write(int, const std::string& data, BattleContext*, BattleFsm*) override { error = data; }
        void on_fsm_paused(BattleContext*) override {}
    } control_;
    BattleFsm fsm_{false};
    BattleContext ctx_;

public:
    explicit SourceBattle(const SeerRobot* robots) : ctx_(&control_, robots, false, 646u) {
        control_.source = &ctx_;
        control_.engine = &fsm_;
        ctx_.enable_tape(true);
        drive();
        check(ctx_.currentState == kDecision && ctx_.need_input(), "start at a real FSM decision");
    }
    BattleContext& context() { return ctx_; }
    std::unique_ptr<BattleCloneBranch> clone(std::string& error) {
        std::lock_guard lock(ctx_.run_mutex);
        return BattleClone::owned_at_decision(ctx_, error);
    }
    void submit(int side, Action action, int index = 0) {
        const int packet[] = {side, static_cast<int>(action), index, 0};
        const auto* bytes = reinterpret_cast<const char*>(packet);
        ctx_.m_buffer.assign(bytes, bytes + sizeof(packet));
        ctx_.is_empty = false;
        drive();
    }
    void play() {
        submit(0, Action::NONE);
        submit(1, Action::NONE);
    }

private:
    void drive() {
        fsm_.run(&ctx_);
        check(control_.error.empty(), "FSM input: " + control_.error);
    }
};

std::unique_ptr<SourceBattle> start(bool last_pet = false) {
    const auto foe = pet(991032), reserve = pet(last_pet ? -1 : 991033);
    const SeerRobot robots[] = {
        SeerRobot({pet(991031), pet(991034), pet(991035), pet(991036), pet(991037), pet(991038)}),
        SeerRobot({foe, reserve, reserve, reserve, reserve, reserve}),
    };
    return std::make_unique<SourceBattle>(robots);
}

std::string trace(const BattleContext& ctx, int key) {
    const auto it = ctx.plugin_storage.find(key);
    if (it == ctx.plugin_storage.end()) return std::string{};
    const auto* stored = it->second.get_if<std::string>();
    return stored ? *stored : std::string{};
}

void append(BattleContext& ctx, int key, char mark) {
    ctx.plugin_storage[key] = trace(ctx, key) + mark;
}

// These compiled-in test watchers only capture a marker by value. Every write
// is to the context passed at delivery, so the audit flag is safe across clones.
int watch(BattleContext& ctx, int owner, char mark, bool cleanup, bool once = false) {
    auto callback = [mark](BattleContext* battle, const BattleEvent& event) {
        append(*battle, kWatch + event.target, mark);
    };
    constexpr auto scope = WatcherScope::TEAM;
    constexpr auto audit = BattleCallbackCopy::Audited;
    if (cleanup) {
        return ctx.event_center_.register_death_cleanup_watcher(
            owner, ctx.roundCount, 0, once, callback, scope, 0, 0, audit);
    }
    return ctx.event_center_.register_watcher(
        EventType::EVENT_DEATH, owner, ctx.roundCount, 0, once, callback, scope, 0, 0, audit);
}

void install_watchers(BattleContext& ctx) {
    watch(ctx, 0, 'A', false);
    watch(ctx, 0, 'B', true);
    watch(ctx, 1, 'C', false);
    watch(ctx, 1, 'D', true);
}

EffectResult record_timing(BattleContext* ctx, const EffectArgs& args) {
    append(*ctx, args.int_args[0], static_cast<char>(args.int_args[1]));
    return EffectResult::kOk;
}

std::unique_ptr<ContinuousEffect> node(const BattleContext& ctx, State state, int owner,
                                       const EffectArgs& args, EffectResult (*fn)(BattleContext*, const EffectArgs&)) {
    return std::make_unique<ContinuousEffect>(Effect(kFixtureEffect, 0, owner, -1, args, fn),
                                              state, owner, -1, ctx.roundCount);
}

void install_timed(BattleContext& ctx) {
    for (int timing = 0; timing < static_cast<int>(kTimings.size()); ++timing) {
        const State state = kTimings[timing];
        for (int side = 0; side < 2; ++side) {
            const int key = kTimed + timing * 2 + side;
            const auto mark = [&](char c) { return node(ctx, state, side, EffectArgs({key, c}), &record_timing); };
            ctx.register_soulmark_effect(state, side, mark('s'));
            ctx.register_suit_effect(state, side, mark('u'));
            ctx.register_skill_effect(state, side, mark('k'));
            ctx.passive_effects.register_effect(state, side, mark('p'), ctx.round_effect_valid_id[side]);
            ctx.register_death_cleanup_effect(state, side, mark('c'));
        }
    }
}

void check_timed(const BattleContext& ctx, int side, const std::string& expected) {
    for (int timing = 0; timing < static_cast<int>(kTimings.size()); ++timing) {
        const auto actual = trace(ctx, kTimed + timing * 2 + side);
        check(actual == expected, "timing " + std::to_string(timing) + " side " + std::to_string(side) +
              ": expected '" + expected + "', got '" + actual + "'");
    }
}

EffectResult adjudicate(BattleContext* ctx, const EffectArgs& args) {
    const int side = args.int_args[0], slot = args.int_args[1], actor = 1 - side;
    const auto policy = static_cast<Policy>(args.int_args[2]);
    const auto expected = static_cast<DefeatResult>(args.int_args[3]);
    if (slot == ctx->on_stage[side]) {
        check(force_hp_to_zero(ctx, side, actor) == HpZeroResult::EXECUTED, "fixture must zero active HP");
    } else {
        ctx->seerRobot[side].elfPets[slot].hp() = 0;  // Synthetic offstage lethal HP write.
    }
    const auto defeat = [&](Policy mode) {
        return mode == Policy::Normal ? defeat_pet(ctx, side, slot, actor, DefeatCause::EFFECT)
                                      : defeat_pet(ctx, side, slot, actor, DefeatCause::EFFECT, mode);
    };
    check(defeat(policy) == expected, "fixture must reach expected defeat result");
    if (expected == DefeatResult::DEFEATED) {
        check(defeat(policy == Policy::Normal ? Policy::CleanupOnly : Policy::Normal) ==
                  DefeatResult::ALREADY_DEAD,
              "repeat defeat must not overwrite the recorded policy or emit again");
    }
    if (const int hp = args.int_args[4]; hp > 0) {
        check(revive_pet(ctx, side, slot, hp) == hp, "fixture must revive before the FSM drains events");
    }
    return EffectResult::kOk;
}

void arm_defeat(BattleContext& ctx, int side, int slot, Policy policy,
                DefeatResult expected = DefeatResult::DEFEATED, int revive_hp = 0) {
    auto effect = node(ctx, kRoundStart, side,
                       EffectArgs({side, slot, static_cast<int>(policy), static_cast<int>(expected), revive_hp}),
                       &adjudicate);
    effect->once_ = true;
    ctx.register_skill_effect(kRoundStart, side, std::move(effect));
}

std::vector<BattleEvent> tape_events(const BattleContext& ctx, EventType type) {
    std::vector<BattleEvent> events;
    for (const auto& sample : ctx.tape_.samples()) {
        for (const auto& event : sample.events) {
            if (event.type == type) events.push_back(event);
        }
    }
    return events;
}

void check_event(const BattleEvent& event, int side, int slot) {
    check(event.actor == 1 - side && event.target == side && event.slot == slot &&
              event.state == static_cast<int>(kRoundStart) && event.cause == static_cast<int>(DefeatCause::EFFECT),
          "victim slot, actor, timing and cause must survive event delivery");
}

void check_latched(const BattleContext& ctx, int side, int slot, Policy policy) {
    check(ctx.is_death_registered(side, slot) && ctx.seerRobot[side].elfPets[slot].hp() == 0 &&
              ctx.pet_defeat_reactions[side][slot] == policy,
          "formal defeat must latch the requested policy on the dead slot");
}

void choose(BattleCloneBranch& branch, int side, int slot) {
    const auto result = branch.submit(side, BranchAction::ChoosePet, slot);
    check(result.ok, "branch death switch: " + result.error);
}

void test_mixed_and_checkpoint() {
    auto source = start();
    auto& ctx = source->context();
    install_watchers(ctx);
    const int once = watch(ctx, 0, '!', false, true);
    install_timed(ctx);
    arm_defeat(ctx, 0, 0, Policy::CleanupOnly);
    arm_defeat(ctx, 1, 0, Policy::Normal);
    source->play();

    check(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input(), "both deaths reach forced switch");
    check_latched(ctx, 0, 0, Policy::CleanupOnly);
    check_latched(ctx, 1, 0, Policy::Normal);
    check_timed(ctx, 0, "c");
    check_timed(ctx, 1, "sukpc");
    check(trace(ctx, kWatch) == "BD" && trace(ctx, kWatch + 1) == "ABCD!" &&
              ctx.event_center_.watchers().count(once) == 0,
          "cleanup-only skips both ordinary watchers and preserves once for the next normal death");
    const auto deaths = tape_events(ctx, EventType::EVENT_DEATH);
    const auto defeats = tape_events(ctx, EventType::EVENT_OPPONENT_DEFEATED);
    check(deaths.size() == 2 && defeats.size() == 2, "one death and one attacker signal per formal defeat");
    for (int side = 0; side < 2; ++side) {
        check_event(deaths[side], side, 0);
        check_event(defeats[side], side, 0);
        check(deaths[side].defeat_reactions == (side == 0 ? Policy::CleanupOnly : Policy::Normal),
              "tape must retain each queued death's policy");
    }

    // Isolate cleanup for the negative admission check: all other test nodes
    // are unverified too and could otherwise mask a missing cleanup-bucket check.
    ctx.skills_effects.clear();
    ctx.soul_mark_effects.clear();
    ctx.suit_effects.clear();
    ctx.passive_effects.clear();
    std::string error;
    check(!source->clone(error) && error.find("unverified timed effect") != std::string::npos,
          "resident unverified cleanup node must reject clone: " + error);
    ctx.death_cleanup_effects.clear();
    auto checkpoint = source->clone(error);
    check(checkpoint != nullptr, "audited watchers and value state must clone: " + error);
    auto& copied = checkpoint->context();
    check_latched(copied, 0, 0, Policy::CleanupOnly);
    check_latched(copied, 1, 0, Policy::Normal);
    check(copied.tape_.samples() == ctx.tape_.samples(), "checkpoint copies the death tape");

    auto replay = checkpoint->clone(error);
    check(replay != nullptr, "saved death-switch checkpoint must be reusable: " + error);
    choose(*replay, 0, 1);
    check(replay->context().currentState == State::CHOOSE_AFTER_DEATH && replay->context().need_input(),
          "first replacement leaves the other side waiting to switch");
    choose(*replay, 1, 1);
    check(copied.currentState == State::CHOOSE_AFTER_DEATH && copied.on_stage[0] == 0 &&
              ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.on_stage[0] == 0,
          "resuming the replay must not advance either saved decision");
    source->submit(0, Action::CHOOSE_PET, 1);
    source->submit(1, Action::CHOOSE_PET, 1);
    check(ctx.currentState == kDecision && ctx.on_stage[0] == 1 && ctx.on_stage[1] == 1 &&
              !ctx.is_death_registered(0, 1) && ctx.pet_defeat_reactions[0][1] == Policy::Normal,
          "forced replacements restore the regular decision with a clean replacement slot");
    check(replay->context().tape_.samples() == ctx.tape_.samples() &&
              replay->context().rng().state() == ctx.rng().state(),
          "identical forced switches replay with identical tape and RNG");

    // Roll back to the checkpoint and revive the active CleanupOnly casualty
    // instead of replacing it. A second death of that exact slot uses Normal.
    check(revive_pet(&copied, 0, 0, 250) == 250 && !copied.is_death_registered(0, 0) &&
              copied.pet_defeat_reactions[0][0] == Policy::Normal,
          "revival resets both death registration and policy");
    choose(*checkpoint, 1, 1);
    check(copied.currentState == kDecision && copied.on_stage[0] == 0,
          "revival cancels only its own forced switch");
    arm_defeat(copied, 0, 0, Policy::Normal);
    for (int side = 0; side < 2; ++side) {
        const auto result = checkpoint->submit(side, BranchAction::Skip);
        check(result.ok, "branch next round: " + result.error);
    }
    check_latched(copied, 0, 0, Policy::Normal);
    check(copied.currentState == State::CHOOSE_AFTER_DEATH && trace(copied, kWatch) == "BDABCD" &&
              trace(ctx, kWatch) == "BD",
          "copied watchers deliver normal reactions on the next death without mutating the source");
    check(tape_events(copied, EventType::EVENT_DEATH).size() == 3 &&
              tape_events(ctx, EventType::EVENT_DEATH).size() == 2,
          "exactly one new death event, only on the resumed branch");
}

void test_legacy_suppression() {
    auto source = start();
    auto& ctx = source->context();
    install_watchers(ctx);
    install_timed(ctx);
    ctx.set_defeat_effects_suppressed(0, true);
    arm_defeat(ctx, 0, 0, Policy::Normal);
    source->play();

    check_latched(ctx, 0, 0, Policy::Normal);
    check(trace(ctx, kWatch) == "CD", "legacy suppression blocks victim-owned watchers, including cleanup");
    check_timed(ctx, 0, "");
    check_timed(ctx, 1, "sukp");
    check(tape_events(ctx, EventType::EVENT_DEATH).size() == 1, "legacy suppression does not remove death fact");
}

void test_offstage_and_intercepted() {
    auto source = start();
    auto& ctx = source->context();
    install_watchers(ctx);
    install_timed(ctx);
    register_death_interceptor(&ctx, {kFixtureEffect, 1, false,
        [](BattleContext* battle, int side, int slot, int, DefeatCause) {
            return side == 1 && revive_pet(battle, side, slot, 100) == 100;
        }});
    arm_defeat(ctx, 0, 1, Policy::CleanupOnly);
    arm_defeat(ctx, 1, 0, Policy::CleanupOnly, DefeatResult::INTERCEPTED);
    source->play();

    check_latched(ctx, 0, 1, Policy::CleanupOnly);
    check(ctx.getPet(1).hp() == 100 && !ctx.is_death_registered(1, 0) &&
              ctx.pet_defeat_reactions[1][0] == Policy::Normal,
          "cleanup-only does not skip interception or latch an intercepted defeat");
    check(ctx.currentState == kDecision && ctx.on_stage[0] == 0 && ctx.getPet(0).hp() > 0,
          "offstage death needs no switch and leaves its active teammate alive");
    check_timed(ctx, 0, "sukp");
    check_timed(ctx, 1, "sukp");
    const auto deaths = tape_events(ctx, EventType::EVENT_DEATH);
    check(deaths.size() == 1 && trace(ctx, kWatch) == "BD" && trace(ctx, kWatch + 1).empty(),
          "only the offstage casualty sends a death notification, and only to cleanup watchers");
    check_event(deaths.front(), 0, 1);
}

void test_queued_policy_survives_revival() {
    auto source = start();
    auto& ctx = source->context();
    const int ordinary = watch(ctx, 0, 'A', false, true);
    ctx.event_center_.register_death_cleanup_watcher(0, ctx.roundCount, 0, false,
        [](BattleContext* battle, const BattleEvent& event) {
            check_event(event, 0, 1);
            check(event.defeat_reactions == Policy::CleanupOnly,
                  "cleanup watcher must see the queued policy, not the revived slot's policy");
            check(battle->seerRobot[0].elfPets[1].hp() == 250 && !battle->is_death_registered(0, 1) &&
                      battle->pet_defeat_reactions[0][1] == Policy::Normal,
                  "offstage slot must already be revived and reset when the event drains");
            append(*battle, kWatch, 'B');
        }, WatcherScope::TEAM);
    arm_defeat(ctx, 0, 1, Policy::CleanupOnly, DefeatResult::DEFEATED, /*revive_hp=*/250);
    source->play();

    check(trace(ctx, kWatch) == "B" && ctx.event_center_.watchers().count(ordinary) == 1,
          "revival before drain must not deliver to or consume the ordinary once watcher");
    check(tape_events(ctx, EventType::EVENT_DEATH).size() == 1 && ctx.currentState == kDecision,
          "pre-drain revival still records one defeat and continues without a forced switch");
}

void test_round_effect_cleanup() {
    auto source = start();
    auto& ctx = source->context();
    constexpr State early = State::BATTLE_DEFEAT_STATUS;
    constexpr State late = State::BATTLE_AFTER_DEFEATED;
    ctx.register_death_cleanup_effect(late, 0, node(ctx, late, 0, EffectArgs({kTimed, 'p'}), &record_timing));
    check(!ctx.has_round_effects(0), "permanent cleanup is not a round effect");
    ctx.register_death_cleanup_effect(early, 0, std::make_unique<ContinuousEffect>(
        Effect(kFixtureEffect, 0, 0, 2, EffectArgs({kTimed, 'f'}), &record_timing),
        early, 0, 2, ctx.roundCount));
    check(ctx.has_round_effects(0), "finite cleanup counts even without other round effects");
    check(break_round_effects(&ctx, 0) == BreakResult::SUCCESS && !ctx.has_round_effects(0),
          "ordinary round break invalidates the finite entry and resets the count");

    arm_defeat(ctx, 0, 0, Policy::CleanupOnly);
    source->play();
    check(trace(ctx, kTimed) == "p", "permanent cleanup remains but the broken finite node must not run");
}

void record_lethal_landing(BattleContext* ctx, const LethalDamageNotice& hit) {
    check(hit.side == 0 && hit.actor == 1 && hit.slot == 0 && hit.round == ctx->roundCount &&
              hit.stage_epoch == ctx->watcher_valid_id[0] && hit.state == kDecision,
          "synchronous hook receives the damage-time victim and stage identity");
    check(static_cast<int>(hit.kind) == *ctx->plugin_storage.at(kTimed + 1).get_if<int>() &&
              ctx->getPet(0).hp() == 0 && !ctx->is_death_registered(0, 0),
          "synchronous hook receives the actual kind and an unadjudicated lethal transition");
    append(*ctx, kTimed, 'L');
    ctx->getPet(0).hp() = 1;
}

void unexpected_lethal_landing(BattleContext*, const LethalDamageNotice&) {
    throw std::runtime_error("a refreshed or stale lethal binding executed");
}

void test_synchronous_lethal_landing() {
    for (DamageKind kind : {DamageKind::NORMAL, DamageKind::FIXED, DamageKind::TRUE_DMG}) {
        auto source = start();
        auto& ctx = source->context();
        ctx.plugin_storage[kTimed + 1] = static_cast<int>(kind);
        ctx.register_lethal_damage_hook(0, 0, kFixtureEffect, &unexpected_lethal_landing);
        ctx.register_lethal_damage_hook(0, 0, kFixtureEffect, &record_lethal_landing);
        std::string error;
        check(!source->clone(error) && error.find("unverified battle callback") != std::string::npos,
              "a live lethal binding must not silently disappear from a clone");
        ctx.event_center_.register_watcher(EventType::EVENT_TAKE_DAMAGE, 0, ctx.roundCount, 0, false,
            [](BattleContext* c, const BattleEvent& e) {
                if (e.target == 0) append(*c, kTimed, 'T');
            }, WatcherScope::TEAM);
        ctx.event_center_.register_watcher(EventType::EVENT_HP_EXHAUSTED, 0, ctx.roundCount, 0, false,
            [](BattleContext* c, const BattleEvent& e) {
                if (e.target == 0) append(*c, kTimed, 'E');
            }, WatcherScope::TEAM);

        deal_damage(&ctx, 0, 1, kind, 1);
        check(ctx.getPet(0).hp() > 0 && trace(ctx, kTimed).empty(), "nonlethal damage does not enter the hook");
        ctx.event_center_.drain(&ctx, ctx.roundCount, ctx.watcher_valid_id);
        check(trace(ctx, kTimed) == "T", "nonlethal damage still publishes its ordinary notification");
        ctx.plugin_storage.erase(kTimed);
        deal_damage(&ctx, 0, 10000, kind, 1);
        check(ctx.getPet(0).hp() == 1 && trace(ctx, kTimed) == "L",
              "the lethal hook finishes before the damage primitive returns or drains legacy watchers");
        ctx.event_center_.drain(&ctx, ctx.roundCount, ctx.watcher_valid_id);
        check(trace(ctx, kTimed) == "LT", "saved HP still publishes damage, but not exhaustion or death");
        check(tape_events(ctx, EventType::EVENT_DEATH).empty(), "inline survival must not be registered as a death");
    }
}

void test_lethal_hook_stage_and_cutoff() {
    auto source = start();
    auto& ctx = source->context();
    ctx.register_lethal_damage_hook(0, 0, kFixtureEffect, &unexpected_lethal_landing);
    ctx.invalidate_on_stage_effects(0);
    ctx.register_lethal_damage_hook(0, 1, kFixtureEffect, &unexpected_lethal_landing);
    std::string error;
    check(source->clone(error) != nullptr, "a stage change removes the former host's binding: " + error);
    ctx.register_lethal_damage_hook(0, 0, kFixtureEffect, &unexpected_lethal_landing);
    check(force_hp_to_zero(&ctx, 0, 1) == HpZeroResult::EXECUTED,
          "direct zeroing is outside the landed damage hook");
    deal_damage(&ctx, 0, 100, DamageKind::TRUE_DMG, 1);
    check(ctx.getPet(0).hp() == 0 && !ctx.is_death_registered(0, 0),
          "another hit on already-zero HP is not a new lethal transition");
}

void test_existing_true_damage_recovery_precedes_hook() {
    auto source = start();
    auto& ctx = source->context();
    constexpr int status = static_cast<int>(AbnormalStatusId::Resolution);
    ctx.abnormal_status_end_round[0][status] = ctx.roundCount + 1;
    check(ctx.has_active_abnormal_status(0, status), "Resolution is active on the target");
    ctx.register_lethal_damage_hook(0, 0, kFixtureEffect, &unexpected_lethal_landing);
    ctx.getPet(0).hp() = 50;
    deal_damage(&ctx, 0, 50, DamageKind::TRUE_DMG, 1);
    check(ctx.getPet(0).hp() == 40 && !ctx.is_death_registered(0, 0),
          "existing same-hit true damage recovery is resolved before the new lethal hook");
}

void nested_lethal_landing(BattleContext* ctx, const LethalDamageNotice& hit) {
    append(*ctx, kTimed, static_cast<char>('0' + hit.side));
    ctx->getPet(hit.side).hp() = 1;
    deal_damage(ctx, 1 - hit.side, 10000, DamageKind::FIXED, hit.side);
}

void test_lethal_hook_reentry() {
    auto source = start();
    auto& ctx = source->context();
    for (int side = 0; side < 2; ++side) {
        ctx.register_lethal_damage_hook(side, 0, kFixtureEffect, &nested_lethal_landing);
    }
    ctx.event_center_.register_watcher(EventType::EVENT_HP_EXHAUSTED, 0, ctx.roundCount, 0, false,
        [](BattleContext* c, const BattleEvent& e) {
            check(e.target == 0 && e.damage_kind == static_cast<int>(DamageKind::FIXED),
                  "the nested fixed hit owns exhaustion, not the initial true hit");
            append(*c, kTimed + 1, 'E');
        }, WatcherScope::TEAM);
    deal_damage(&ctx, 0, 10000, DamageKind::TRUE_DMG, 1);
    check(trace(ctx, kTimed) == "01" && ctx.getPet(0).hp() == 0 && ctx.getPet(1).hp() == 1,
          "the opposite side may respond inline, but the in-flight side cannot recurse");
    check(trace(ctx, kTimed + 1) == "E",
          "the new lethal transition owns the queued exhaustion, not the rescued first hit");
}

void adjudicate_inside_lethal_hook(BattleContext* ctx, const LethalDamageNotice& hit) {
    check(defeat_pet(ctx, hit.side, hit.slot, hit.actor, DefeatCause::DAMAGE) == DefeatResult::DEFEATED,
          "the hook's synchronous operation truly registers death");
}

void test_no_exhaustion_after_inline_defeat() {
    auto source = start();
    auto& ctx = source->context();
    ctx.register_lethal_damage_hook(0, 0, kFixtureEffect, &adjudicate_inside_lethal_hook);
    ctx.event_center_.register_watcher(EventType::EVENT_DEATH, 0, ctx.roundCount, 0, false,
        [](BattleContext* c, const BattleEvent&) { append(*c, kTimed, 'D'); }, WatcherScope::TEAM);
    ctx.event_center_.register_watcher(EventType::EVENT_HP_EXHAUSTED, 0, ctx.roundCount, 0, false,
        [](BattleContext* c, const BattleEvent&) { append(*c, kTimed, 'E'); }, WatcherScope::TEAM);
    deal_damage(&ctx, 0, 10000, DamageKind::TRUE_DMG, 1);
    ctx.event_center_.drain(&ctx, ctx.roundCount, ctx.watcher_valid_id);
    check(ctx.is_death_registered(0, 0) && trace(ctx, kTimed) == "D",
          "formal death during the hook leaves no stale pre-death event");
}

void test_damage_delivery_groups() {
    EventCenter events;
    constexpr auto damage = EventType::EVENT_TAKE_DAMAGE;
    constexpr auto tape_only = EventType::EVENT_DAMAGE_PACKET;
    constexpr int group = 7;
    std::string callbacks;
    std::vector<BattleEvent> deliveries;
    events.set_delivery_sink(&deliveries);
    auto grouped = [&](int round, int duration, auto callback) {
        return events.register_watcher(damage, 0, round, duration, false, callback,
                                       WatcherScope::ON_STAGE, 1, 0, BattleCallbackCopy::Unverified, group);
    };
    grouped(0, 1, [&](BattleContext*, const BattleEvent&) { callbacks += 'X'; });
    const int first = grouped(1, 0, [&](BattleContext*, const BattleEvent& e) {
        callbacks += 'A';
        events.remove_watcher(first);
        events.emit(e);
        events.drain(nullptr, 1);
    });
    grouped(1, 0, [&](BattleContext*, const BattleEvent&) { callbacks += 'B'; });
    events.register_watcher(damage, 0, 1, 0, false,
        [&](BattleContext*, const BattleEvent&) { callbacks += 'C'; });
    events.register_watcher(tape_only, 0, 1, 0, false,
        [&](BattleContext*, const BattleEvent&) { callbacks += 'Y'; });

    const BattleEvent hit{damage, 1, 0, 20};
    BattleEvent packet{tape_only, 1, 0};
    packet.nominal_amount = 20;
    packet.target_stage = {0, 1};
    events.emit(hit);
    events.emit(hit);
    events.emit(packet);
    events.drain(nullptr, 1);

    check(callbacks == "ABCCBC", "equal hits and nested drains each get one live group; ordinary watchers remain independent");
    check(deliveries == std::vector<BattleEvent>{hit, hit, hit, packet},
          "the nominal packet stays in tape order without running a watcher");
}

void test_red_damage_stage_identity() {
    auto source = start();
    auto& ctx = source->context();
    const EventStageIdentity target{ctx.on_stage[0], ctx.watcher_valid_id[0]};
    const EventStageIdentity actor{ctx.on_stage[1], ctx.watcher_valid_id[1]};
    bool saw_damage = false;
    ctx.event_center_.register_watcher(EventType::EVENT_TAKE_DAMAGE, 0, ctx.roundCount, 0, false,
        [&](BattleContext*, const BattleEvent& e) {
            check(e.target_stage == target && e.actor_stage == actor,
                  "queued red damage retains both original stage identities");
            saw_damage = true;
        }, WatcherScope::TEAM);
    deal_damage(&ctx, 0, 1, DamageKind::NORMAL, 1);
    ctx.invalidate_on_stage_effects(0);
    ctx.invalidate_on_stage_effects(1);
    ctx.event_center_.drain(&ctx, ctx.roundCount, ctx.watcher_valid_id);
    check(saw_damage, "red damage materializes identity before stage changes");
}

void test_terminal_cleanup() {
    auto source = start(true);
    auto& ctx = source->context();
    install_watchers(ctx);
    install_timed(ctx);
    arm_defeat(ctx, 1, 0, Policy::CleanupOnly);
    source->play();

    check(ctx.finish_flag && ctx.currentState == State::FINISHED && !ctx.need_input() &&
              ctx.settlement_alive_count(1) == 0,
          "last-pet cleanup-only defeat terminates without a forced switch");
    const auto deaths = tape_events(ctx, EventType::EVENT_DEATH);
    check(deaths.size() == 1 && trace(ctx, kWatch + 1) == "BD", "terminal death still delivers its cleanup watchers");
    check_event(deaths.front(), 1, 0);
    check_timed(ctx, 1, "");  // Terminal funnel skips the later victim timings.
}

}  // namespace

int main() {
    try {
        test_mixed_and_checkpoint();
        test_legacy_suppression();
        test_offstage_and_intercepted();
        test_queued_policy_survives_revival();
        test_round_effect_cleanup();
        test_synchronous_lethal_landing();
        test_lethal_hook_stage_and_cutoff();
        test_existing_true_damage_recovery_precedes_hook();
        test_lethal_hook_reentry();
        test_no_exhaustion_after_inline_defeat();
        test_damage_delivery_groups();
        test_red_damage_stage_identity();
        test_terminal_cleanup();
        std::cout << "death reaction lanes PASS\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
