// K512 · 1166：解除自身能力下降效果，解除成功则下{0}回合先制+{1}。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets （本地只读双表 2/2）。
// 四载体 28737/30695/30828/34037 的本效果参数分别 [2,2]/[1,3]/[2,2]/[2,2]。
// 成功只认正式 clear_stat_drops 返回 >0；STAT_DROP_LOCK 返回0，不能仅查有负槽。
// 〔源: src/primitives/battle_primitives.cpp:1638-1659〕
// NextRounds + FIRST_MOVE_RIGHT 复用现有桥，不能写 ROUND_START 后被先制清零吞掉。
// 〔源: resources/moves_lib/common.h:39-50〕 〔源: resources/moves_lib/common.h:218-228〕
// 同源覆盖/离场/断回合沿既有 ON_STAGE 桶生命周期，不另造刷新或失效规则。
// 〔源: include/effects/timed_bucket.h:38-45〕 〔源: include/effects/timed_bucket.h:59-82〕
// 窗载荷保留 [owner,target,rounds,priority] 供 fullstate 正确代入两参模板；
// tick 仅适配到既有三参先制桥，不私存状态。场景 T9010–T9019。

#include "common.h"

namespace {
EffectResult priority_1166_tick(BattleContext* ctx, const EffectArgs& args) {
    if (!ctx || !args.int_args || args.int_count < 4) {
        return EffectResult::kOk;
    }
    const EffectArgs priority_args(std::vector<int>{args.int_args[0], args.int_args[1],
                                                   args.int_args[3]});
    return effect_move_right_priority_bonus(ctx, priority_args);
}

EffectResult clear_drops_1166(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 1166, args, "需要 ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 4, 1166, args,
                     "1166 布局=[owner,target,rounds,priority]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int rounds = args.int_args[2];
    const int priority = args.int_args[3];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target == 1 - owner, 1166, args,
                     "需要 owner/target 为双方");
    EFFECT_ARG_GUARD(rounds > 0 && priority > 0, 1166, args, "需要 rounds/priority > 0");
    if (!g_core || !g_core->clear_stat_drops || g_core->clear_stat_drops(ctx, owner) <= 0) {
        return EffectResult::kOk;
    }
    register_next_rounds_effect(ctx, State::BATTLE_FIRST_MOVE_RIGHT, owner, 1166, rounds,
                                {owner, target, rounds, priority}, &priority_1166_tick);
    return EffectResult::kOk;
}
}  // namespace

SKILL_EFFECT(1166, clear_drops_1166)
