// K513 / 1580：“出手时对手体力高于最大体力的1/{0}”才按本次伤害{1}%恢复。
// 数据 https://github.com/SeerAPI/seer-unity-assets ，2026-11-24本区只读核验：
// effect_info.args_num=side_effect.arg_count=2；34191=[2,50]、34253=[2,50]、
// 37214=[2,100]。前两技含已有1581；此处不修改或补写兄弟效果。
// 默认HIT/SKILL_EFFECT节点采门（不是选择期或扣血后），同族1581亦在本节点判门。
// 〔源: src/entities/skills.cpp:193-194〕〔源: src/entities/skills.cpp:290-291〕
// 〔源: resources/moves_lib/lingchao_skills.cpp:87-102〕
// 严格比较用64位hp*denom>max_hp，避免整数除法取整与乘法溢出；0/负行参静默关门，
// 不回落默认档。“造成伤害”沿634/518的攻击红伤实扣建模，非官方实盘结论：
// 不读裸伤raw、管线final或last_landed_hit.remaining，不包含同链粉伤/真伤/属性直伤。
// 〔源: resources/moves_lib/k470_attack_end_heal_and_hp_drain.cpp:327-349〕
// 〔源: src/primitives/battle_primitives.cpp:1114-1120〕
// 〔源: src/primitives/battle_primitives.cpp:1160-1164〕
// 监听沿518：once=false过滤后自拆；round/skill_use_seq/ON_STAGE epoch隔离；
// AFTER_ACTION一次性桥回收全盾/零伤未触发监听，不留“下一次”吸血窗或storage键。
// 〔源: resources/moves_lib/k498_damage_gate_stat.cpp:83-106〕
// 恢复只走正式heal_amount，吃封回血/恢复修正/上限钳制并产生真实恢复事件。
// 〔源: src/primitives/battle_primitives.cpp:1490-1496〕
// 〔源: src/primitives/battle_primitives.cpp:1513-1531〕
// 锁定场景9020–9029：真实FSM、双侧先后手、链内前后变化、盾/截断/失效及监听回收。

#include "common.h"
#include <memory>
#include <numerical-calculation/calculation.h>

namespace {
EffectResult remove_1580_watch(BattleContext* ctx, const EffectArgs& args) {
    if (ctx && args.int_args && args.int_count >= 2) {
        ctx->event_center_.remove_watcher(args.int_args[1]);
    }
    return EffectResult::kOk;
}
EffectResult effect_1580_foe_hp_attack_heal(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 1580, args, "需要ctx");
    EFFECT_ARG_GUARD(args.int_args && args.int_count >= 4, 1580, args,
                     "1580布局=[owner,target,分母,恢复百分点]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int denom = args.int_args[2];
    const int pct = args.int_args[3];
    EFFECT_ARG_GUARD(owner >= 0 && owner < 2 && target >= 0 && target < 2 && owner != target,
                     1580, args, "需要互异双方");
    if (!g_core || !g_core->heal_amount || denom <= 0 || pct <= 0
        || ctx->getPet(owner).hp() <= 0 || ctx->getPet(target).hp() <= 0) {
        return EffectResult::kOk;
    }
    const int max_hp = max_hp_of(ctx, target);
    if (static_cast<int64_t>(ctx->getPet(target).hp()) * denom <= max_hp) {
        return EffectResult::kOk;
    }
    const int round = ctx->roundCount;
    const int seq = ctx->skill_use_seq[owner];
    const auto watch_id = std::make_shared<int>(0);
    *watch_id = ctx->event_center_.register_watcher(
        EventType::EVENT_TAKE_DAMAGE, owner, round, /*duration_rounds=*/1, /*once=*/false,
        [owner, target, pct, round, seq, watch_id](BattleContext* c, const BattleEvent& ev) {
            if (!c || c->roundCount != round || c->skill_use_seq[owner] != seq) return;
            if (ev.actor != owner || ev.target != target) return;
            if (ev.damage_kind != static_cast<int>(DamageKind::NORMAL)) return;
            if (ev.state != static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE)
                && ev.state != static_cast<int>(State::BATTLE_SECOND_ATTACK_DAMAGE)) return;
            c->event_center_.remove_watcher(*watch_id);
            if (ev.amount > 0 && c->getPet(owner).hp() > 0) {
                const int amount = checked_pct_mul(ev.amount, pct - 100, "effect_1580_heal");
                (void)g_core->heal_amount(c, owner, amount);
            }
        }, WatcherScope::ON_STAGE, ctx->watcher_valid_id[owner], /*source_effect_id=*/1580);
    for (State st : {State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION}) {
        Effect cleanup(1580, 0, owner, /*left_round=*/0,
                       EffectArgs(std::vector<int>{owner, *watch_id}), &remove_1580_watch);
        auto ce = std::make_unique<ContinuousEffect>(cleanup, st, owner, 1, round);
        ce->source_id_ = 1580;
        ctx->register_skill_effect(st, owner, std::move(ce));
    }
    return EffectResult::kOk;
}
}  // namespace
SKILL_EFFECT(1580, effect_1580_foe_hp_attack_heal)
