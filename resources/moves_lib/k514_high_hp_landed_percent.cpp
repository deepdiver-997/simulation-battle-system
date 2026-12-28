// K514 · 1553：高体力门下，攻击后附加造成伤害值{1}%的百分比伤害。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets （本区2026-11-24只读核库）。
// 两表2/2；37200纯链[2,30]；34033全链828[]→1553[2,100]→1554[2,15,1]。
// 34033重复尾[2,100,2,15,1]不被loader消费，不改库、不把尾参拼给1553。
// 〔源: src/db/official_data_repository.cpp:170-186〕
// 门在SKILL_EFFECT读当前HP，严格hp*denominator>max_hp；不是选择时，也不在
// 事件晚投递时重判。与同链1554的低体力腿共享命中时快照（等于时两腿皆闭），
// 沿634条件门先采样/伤害后取实扣的形态；这是仓内建模选择，尚无官方时点实测。
// 〔源: resources/moves_lib/k502_round_fixed_and_lowhp_immunity.cpp:90-103〕
// 〔源: resources/moves_lib/k470_attack_end_heal_and_hp_drain.cpp:95-107〕
// 基数沿518：本次NORMAL、actor/target、ATTACK_DAMAGE、当轮当次skill_use_seq，
// 用ev.amount（盾后/超杀截断的实扣），不读raw_attack_damage或resolvedDamage.final。
// 〔源: resources/moves_lib/k498_damage_gate_stat.cpp:80-105〕
// 〔源: src/primitives/battle_primitives.cpp:1114-1120〕
// 〔源: src/primitives/battle_primitives.cpp:1160-1164〕
// 回调先自拆再发粉，避免二次追伤；once=false，异类事件不提前消费。全挡/全盾由
// 本次行动的 AFTER_ACTION 桥注销。桥仅做清理，不随断回合作废，执行即擦除；
// 换宠仍由事件中心即时清掉 ON_STAGE 监听。回调共享只读句柄，只访问投递方对局。
// 〔源: include/effects/event_center.h:509-523〕〔源: src/effects/timed_bucket.cpp:26-43〕
// 通常每个State桶后drain；致死信号可提前drain。两者均在落血后，不统一到回合末。
// 〔源: src/fsm/battleFsm.cpp:1399-1409〕
// 〔源: src/primitives/battle_primitives.cpp:55-71〕
// 值已算出走PERCENT_VALUE，吃百分比抗性/免粉/护罩与正式致死；非FIXED或最大HP%。
// 〔源: src/primitives/battle_primitives.cpp:992-1003〕
// 0%显式关闸；乘区统一checked_pct_mul。双方倒地不再发额外伤害/零血检测副作用。
// 〔源: include/numerical-calculation/calculation.h:13-29〕

#include "common.h"
#include <numerical-calculation/calculation.h>

namespace {
constexpr int kCleanupTag = -1;  // 区分桥的内部参数与官方技能切片。

EffectResult effect_1553_high_hp_landed_percent(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 1553, args, "需要ctx");
    // 克隆按 id 和函数指针共同验收桶节点；清理桥复用已审计入口，参数由桶自持。
    if (args.int_args && args.int_count == 3 && args.int_args[1] == kCleanupTag) {
        ctx->event_center_.remove_watcher(args.int_args[2]);
        return EffectResult::kOk;
    }
    EFFECT_ARG_GUARD(args.int_args && args.int_count >= 4, 1553, args,
                     "1553布局=[owner,target,体力除数,百分比]");
    const int owner = args.int_args[0], target = args.int_args[1];
    const int denominator = args.int_args[2], pct = args.int_args[3];
    EFFECT_ARG_GUARD(owner >= 0 && owner < 2 && target >= 0 && target < 2 && owner != target,
                     1553, args, "需要不同的双方");
    EFFECT_ARG_GUARD(denominator > 0 && pct >= 0, 1553, args, "正除数与非负百分比");
    if (!g_core || !g_core->deal_pink_damage || pct == 0
        || ctx->getPet(owner).hp() <= 0 || ctx->getPet(target).hp() <= 0
        || static_cast<long long>(ctx->getPet(owner).hp()) * denominator <= max_hp_of(ctx, owner)) {
        return EffectResult::kOk;
    }
    const int round = ctx->roundCount, seq = ctx->skill_use_seq[owner];
    const auto watch_slot = std::make_shared<int>(0);
    const int watch_id = ctx->event_center_.register_watcher(
        EventType::EVENT_TAKE_DAMAGE, owner, round, /*duration_rounds=*/1, /*once=*/false,
        [owner, target, pct, round, seq, id = std::shared_ptr<const int>(watch_slot)]
        (BattleContext* c, const BattleEvent& ev) {
            if (!c || c->roundCount != round || c->skill_use_seq[owner] != seq) return;
            if (ev.actor != owner || ev.target != target) return;
            if (ev.damage_kind != static_cast<int>(DamageKind::NORMAL)) return;
            if (ev.state != static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE)
                && ev.state != static_cast<int>(State::BATTLE_SECOND_ATTACK_DAMAGE)) return;
            c->event_center_.remove_watcher(*id);
            if (ev.amount <= 0 || c->getPet(owner).hp() <= 0 || c->getPet(target).hp() <= 0) return;
            const int amount = checked_pct_mul(ev.amount, pct - 100, "1553 landed percent");
            if (amount > 0) {
                (void)g_core->deal_pink_damage(c, target, amount, DamageKind::PERCENT_VALUE, owner);
            }
        }, WatcherScope::ON_STAGE, ctx->watcher_valid_id[owner], /*source_effect_id=*/1553,
        BattleCallbackCopy::Audited);
    *watch_slot = watch_id;  // 注册只入表，不投递；此后所有闭包仅持 const 视图。

    const State st = acting_side_is_first(ctx) ? State::BATTLE_FIRST_AFTER_ACTION
                                               : State::BATTLE_SECOND_AFTER_ACTION;
    Effect cleanup(1553, 0, owner, 0,
                   EffectArgs(std::vector<int>{owner, kCleanupTag, watch_id}),
                   &effect_1553_high_hp_landed_percent);
    auto ce = std::make_unique<ContinuousEffect>(std::move(cleanup), st, owner, 1, round);
    ce->source_id_ = 1553;
    ce->scope_ = EffectScope::TEAM;  // 仅注销句柄；断回合不能跳过清理。
    ce->once_ = true;
    ctx->register_skill_effect(st, owner, std::move(ce));
    return EffectResult::kOk;
}
}  // namespace

SKILL_EFFECT_AUDITED(1553, effect_1553_high_hp_landed_percent)
