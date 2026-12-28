// 艾夏拉（3673）魂印 1249。依据：effect_icon 行 959，
// https://github.com/SeerAPI/seer-unity-assets ；亡语武装口径按实测：认最终先手，不认是否成功用招。
#include "common.h"

#include <fsm/battleFsm.h>
#include <cstdio>
#include <iterator>

namespace {

constexpr int kAishala = 3673;
constexpr int kMark = 1249;
constexpr int kPriorityBonus = 124901;
constexpr int kRevengeWatcher = 124902;
constexpr int kMitigationInstalled = 124903;
constexpr int kArgCount = 6;

bool decode_active(const StorageValue& stored, DecodedValue& out) {
    if (any_int_or(stored) <= 0) return false;
    std::snprintf(out.text, sizeof(out.text), "true");
    return true;
}

bool decode_priority(const StorageValue& stored, DecodedValue& out) {
    const auto* value = stored.get_if<int>();
    if (!value) return false;
    std::snprintf(out.text, sizeof(out.text), "%d", *value);
    return true;
}

ElfPet* bound_host(BattleContext& ctx, int owner, int slot) {
    if (owner < 0 || owner > 1 || slot < 0 || ctx.on_stage[owner] != slot || ctx.is_boss_challenge) {
        return nullptr;
    }
    auto& roster = ctx.seerRobot[owner].elfPets;
    if (slot >= static_cast<int>(roster.size())) return nullptr;
    auto& pet = roster[slot];
    return pet.id == kAishala && pet.soulMark.id == kMark && pet.soulMark.monster_id == kAishala &&
                   pet.soulMark.args.owned_int_args.size() == kArgCount
               ? &pet : nullptr;
}

ElfPet* bound_host(BattleContext* ctx, const EffectArgs& args) {
    if (!ctx || !args.int_args || args.int_count < 3) return nullptr;
    return bound_host(*ctx, args.int_args[0], resolve_subject_slot_from_args(args));
}

bool selected_skill(const BattleContext& ctx, int side) {
    return ctx.roundChoice[side][0] == static_cast<int>(BattleFsm::ActionType::SELECT_SKILL);
}

void clear_revenge(BattleContext& ctx, ElfPet& host) {
    auto it = host.on_stage_storage.find(kRevengeWatcher);
    if (it == host.on_stage_storage.end()) return;
    ctx.event_center_.remove_watcher(any_int_or(it->second));
    host.on_stage_storage.erase(it);
}

void sleep_if_alive(BattleContext& ctx, int owner, int target, int anomaly) {
    if (anomaly == static_cast<int>(AbnormalStatusId::Sleep) && ctx.on_stage[target] >= 0 &&
        ctx.getPet(target).hp() > 0) {
        g_core->apply_anomaly(&ctx, target, anomaly, /*duration_rounds=*/-1, owner);
    }
}

EffectResult arm_red_mitigation(BattleContext* ctx, const EffectArgs& args) {
    auto* host = bound_host(ctx, args);
    if (!host || host->hp() <= 0 || host->on_stage_storage.contains(kMitigationInstalled)) {
        return EffectResult::kOk;
    }
    const int pct = std::clamp(host->soulMark.args.owned_int_args[1], 0, 100);
    if (pct == 0) return EffectResult::kOk;
    const int owner = args.int_args[0];
    const int slot = ctx->on_stage[owner];
    host->on_stage_storage[kMitigationInstalled] = 1;
    ctx->register_damage_effect(DamagePhase::REDUCE_PCT, owner, DamageEffectCategory::MITIGATE,
        [slot, pct](BattleContext* c, int side) {
            auto& damage = c->resolvedDamage;
            if (damage.isRed && damage.final > 0 && damage.defenderId == side &&
                damage.attackerId == 1 - side && c->is_second_mover(side) &&
                selected_skill(*c, 1 - side) && bound_host(*c, side, slot)) {
                damage.final = damage.final * (100 - pct) / 100;
            }
        });
    return EffectResult::kOk;
}

EffectResult first_mover_amp(BattleContext* ctx, const EffectArgs& args) {
    const auto* host = bound_host(ctx, args);
    if (host && host->hp() > 0) {
        // This bucket belongs to the actual first mover. The regular AMP stage
        // adds this contribution with other attack-damage bonuses.
        ctx->ws.damage_add_pct[args.int_args[0]] += host->soulMark.args.owned_int_args[0];
    }
    return EffectResult::kOk;
}

EffectResult on_round_start(BattleContext* ctx, const EffectArgs& args) {
    auto* host = bound_host(ctx, args);
    if (!host || !g_core) return EffectResult::kOk;
    clear_revenge(*ctx, *host);
    host->on_stage_storage.erase(kPriorityBonus);
    const int owner = args.int_args[0];
    const int foe = 1 - owner;
    if (host->hp() <= 0 || ctx->on_stage[foe] < 0 || ctx->getPet(foe).hp() <= 0) {
        return EffectResult::kOk;
    }
    const auto& params = host->soulMark.args.owned_int_args;
    const auto& levels = ctx->ability_levels[foe];
    const bool foe_boosted = std::any_of(std::begin(levels), std::end(levels),
                                        [](int level) { return level > 0; });
    if (foe_boosted) {
        if (g_core->clear_stat_boosts_as(ctx, foe, owner) > 0) {
            sleep_if_alive(*ctx, owner, foe, params[2]);
        }
    } else {
        host->on_stage_storage[kPriorityBonus] = params[3];
    }
    return EffectResult::kOk;
}

EffectResult apply_priority(BattleContext* ctx, const EffectArgs& args) {
    auto* host = bound_host(ctx, args);
    if (!host || host->hp() <= 0) return EffectResult::kOk;
    auto it = host->on_stage_storage.find(kPriorityBonus);
    if (it != host->on_stage_storage.end()) {
        if (selected_skill(*ctx, args.int_args[0])) {
            ctx->ws.preemptive_level[args.int_args[0]] += any_int_or(it->second);
        }
        host->on_stage_storage.erase(it);
    }
    return EffectResult::kOk;
}

EffectResult arm_revenge(BattleContext* ctx, const EffectArgs& args) {
    auto* host = bound_host(ctx, args);
    if (!host || host->hp() <= 0 || !g_core || host->on_stage_storage.contains(kRevengeWatcher)) {
        return EffectResult::kOk;
    }
    const int owner = args.int_args[0];
    if (!selected_skill(*ctx, owner)) return EffectResult::kOk;
    const int slot = ctx->on_stage[owner];
    const int epoch = ctx->watcher_valid_id[owner];
    const int round = ctx->roundCount;
    const int sleep = host->soulMark.args.owned_int_args[4];
    // FIRST_ACTION_START runs only for the winning side and before control can skip its move.
    const int watcher = ctx->event_center_.register_watcher(EventType::EVENT_DEATH, owner, round, 1, false,
        [owner, slot, epoch, round, sleep](BattleContext* c, const BattleEvent& ev) {
            if (ev.target != owner || ev.slot != slot || c->roundCount != round ||
                c->watcher_valid_id[owner] != epoch) return;
            auto* bearer = bound_host(*c, owner, slot);
            if (!bearer || bearer->hp() > 0 || !c->is_death_registered(owner, slot)) return;
            clear_revenge(*c, *bearer);
            const int foe = 1 - owner;
            if (c->on_stage[foe] < 0) return;
            const bool broke_rounds = g_core->break_round_effects(c, foe) == BreakResult::SUCCESS;
            const bool cleared_boosts = g_core->clear_stat_boosts_as(c, foe, owner) > 0;
            if (broke_rounds || cleared_boosts) sleep_if_alive(*c, owner, foe, sleep);
        }, WatcherScope::ON_STAGE, epoch);
    host->on_stage_storage[kRevengeWatcher] = watcher;
    return EffectResult::kOk;
}

EffectResult on_round_completion(BattleContext* ctx, const EffectArgs& args) {
    if (auto* host = bound_host(ctx, args)) {
        clear_revenge(*ctx, *host);
        host->on_stage_storage.erase(kPriorityBonus);
    }
    return EffectResult::kOk;
}

SoulMarkNodeRef node(State state, EffectFn fn, bool early = false) {
    return {state, fn, /*once=*/false, early, SoulScope::STAGE, /*boss_invalid=*/true};
}

}  // namespace

STATE_DISPLAY_FN(kPriorityBonus, "艾夏拉·常之劫先制", decode_priority);
STATE_DISPLAY_FN(kRevengeWatcher, "艾夏拉·常之惩已武装", decode_active);
STATE_DISPLAY_FN(kMitigationInstalled, "艾夏拉·常之罚减伤判定", decode_active);

SOUL_PROGRAM(kMark,
             {node(State::OPERATION_ENTER_EXIT_STAGE, &arm_red_mitigation, /*early=*/true),
              node(State::BATTLE_ROUND_START, &on_round_start),
              node(State::BATTLE_FIRST_MOVE_RIGHT, &apply_priority),
              node(State::BATTLE_FIRST_ACTION_START, &arm_revenge),
              node(State::BATTLE_FIRST_BEFORE_SKILL_HIT, &first_mover_amp),
              node(State::BATTLE_ROUND_COMPLETION, &on_round_completion)});
