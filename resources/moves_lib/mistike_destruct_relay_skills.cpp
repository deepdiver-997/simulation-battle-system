// 904（堕之绝响 19473 等）："己方免疫下…次受到的异常状态"，自爆后接棒授盾、封属。
// 2148 的队伍次免与 2213 的伤后自爆口径：若这一击先击倒对手，传承保留、自身留 1 点。
// 盾与封属同属 904「己方下只精灵出战时」子句。载体图鉴：https://news.4399.com/gonglue/seer/tujian/996677.htm

#include "common.h"

#include <cstdio>

namespace {

constexpr int kDestructRelay = 904;
constexpr int kMistikeRelayWatchBase = 9040900;  // +side：待接棒监听的句柄，全场槽。

bool remove_relay_watch(BattleContext* ctx, int owner) {
    const auto watch = ctx->plugin_storage.find(kMistikeRelayWatchBase + owner);
    if (watch == ctx->plugin_storage.end()) {
        return false;
    }
    ctx->event_center_.remove_watcher(any_int_or(watch->second));
    ctx->plugin_storage.erase(watch);
    return true;
}

EffectResult mistike_destruct_relay(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx && args.int_args && (args.int_count == 5 || args.int_count == 6),
                     kDestructRelay, args, "需要 [己, 对手, 次免, 护盾, 封属回合, 施放槽?]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int immunities = args.int_args[2];
    const int shield = args.int_args[3];
    const int rounds = args.int_args[4];
    EFFECT_ARG_GUARD(owner >= 0 && owner < 2 && target == 1 - owner &&
                         immunities >= 0 && shield >= 0 && rounds >= 0,
                     kDestructRelay, args, "需要合法双方与非负参数");
    const int slot = ctx->on_stage[owner];
    ElfPet& caster = ctx->getPet(owner);
    if (caster.hp() <= 0) {
        return EffectResult::kOk;
    }

    if (args.int_count == 5) {
        (void)g_core->break_round_effects(ctx, target);
        if (immunities > 0) {
            ctx->grant_immunity(owner, ImmunityType::ANOMALY, coverage_all(), 0, 0, 0,
                                false, EffectScope::TEAM, immunities, kDestructRelay);
        }
        // 先完整结算载体本身的攻击，再检查自损。桥和技能用同一个审计入口。
        const State phase = acting_side_is_first(ctx) ? State::BATTLE_FIRST_AFTER_ACTION
                                                      : State::BATTLE_SECOND_AFTER_ACTION;
        const int round = ctx->roundCount;
        Effect effect(kDestructRelay, 0, owner, 0,
                      EffectArgs({owner, target, immunities, shield, rounds, slot}), &mistike_destruct_relay);
        ContinuousEffect settle(std::move(effect), phase, owner, 1, round);
        settle.source_id_ = kDestructRelay;
        settle.scope_ = EffectScope::TEAM;
        settle.once_ = true;
        ctx->register_skill_effect(phase, owner, std::move(settle));
        return EffectResult::kOk;
    }

    if (slot != args.int_args[5]) {
        return EffectResult::kOk;
    }
    if (shield > 0 || rounds > 0) {
        (void)remove_relay_watch(ctx, owner);
        const int watch_id = ctx->event_center_.register_watcher(
            EventType::EVENT_ENTER_STAGE, owner, ctx->roundCount, 0, false,
            [owner, target, shield, rounds](BattleContext* branch, const BattleEvent& event) {
                if (event.actor != owner || !remove_relay_watch(branch, owner)) {
                    return;
                }
                if (shield > 0) {
                    branch->getPet(owner).shield_bank_.add(0, shield, kDestructRelay, 0);
                }
                if (rounds > 0) {
                    g_core->seal_skill(branch, owner, target, kDestructRelay, true, false, 0, rounds,
                                       true, -1, EffectScope::TEAM, false, 100, false);
                }
            }, WatcherScope::TEAM, 0, kDestructRelay, BattleCallbackCopy::Audited);
        ctx->plugin_storage[kMistikeRelayWatchBase + owner] = watch_id;
    }
    if (ctx->getPet(target).hp() <= 0) {
        caster.hp() = 1;
        return EffectResult::kOk;
    }
    caster.hp() = 0;
    (void)g_core->defeat_pet(ctx, owner, slot, target, DefeatCause::HP_CONSUME);
    return EffectResult::kOk;
}

bool decode_relay_pending(const StorageValue& stored, DecodedValue& out) {
    if (any_int_or(stored) <= 0) {
        return false;
    }
    std::snprintf(out.text, sizeof(out.text), "%s", "待接棒");
    return true;
}

}  // namespace

SKILL_EFFECT_AUDITED(kDestructRelay, mistike_destruct_relay)
STATE_DISPLAY_FN(9040900, "自爆接棒(方0)", decode_relay_pending)
STATE_DISPLAY_FN(9040901, "自爆接棒(方1)", decode_relay_pending)
