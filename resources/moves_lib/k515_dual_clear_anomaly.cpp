// K515 · 1321：短句锚点“消除任意一项成功”。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets ，只读库双表均2参：
// {0}=概率，{1}=异常码；31757=[100,6]、36940纯链=[100,6]、38258=[100,2]。
// 完整链及零剩余由 scenario_9040_k515_dual_clear_anomaly 的 T9040 锁定。
// 两个正式清除各执行一次，不能把函数调用写在 || 内让第二清除被短路；
// 成功只认实际返回>0，不认“清除前存在该等级”。STAT_DROP_LOCK / STAT_CLEAR
// 保护分别令清弱 / 消强返回0，负槽/正槽、本体/视图和事件均交给正式原语。
// 〔源: src/primitives/battle_primitives.cpp:1579-1605〕
// 〔源: src/primitives/battle_primitives.cpp:1638-1659〕
// 同类判据为623的清弱成功门、1978的消强后异常；1321合并两门、只申报一次。
// 〔源: resources/moves_lib/j_must_crit_window.cpp:77-83〕
// 〔源: resources/moves_lib/j_purge_success2.cpp:329-337〕
// 普通HIT、FIRST/SECOND_SKILL_EFFECT，在伤害前落地；不是选择期/伤害后/驻留窗。
// 〔源: src/entities/skills.cpp:193-195〕
// 概率直接送现代异常正式入口（ChanceSource::Skill），含显式0/中间值/100；
// 不预掷、不额外掷RNG、不补默认100；闸门→概率→免疫/反弹/抗性沿内核契约。
// 〔源: src/primitives/battle_primitives.cpp:231-264〕
// 〔源: include/primitives/battle_primitives.h:81-95〕
// 持续时间沿公共默认2回合，无本效果专属官方时长实测；PVE/boss差异不在本单裁定。
// 〔源: include/primitives/battle_primitives.h:63-69〕
// 无私有storage、票或延迟回调；38258的1048可当次读取新烧伤，698保持原链。

#include "common.h"

namespace {
EffectResult effect_1321_dual_clear_anomaly(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 1321, args, "需要ctx");
    EFFECT_ARG_GUARD(args.int_args && args.int_count >= 4, 1321, args,
                     "1321布局=[owner,target,概率,异常码]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int chance = args.int_args[2];
    const int anomaly = args.int_args[3];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target == 1 - owner, 1321, args,
                     "需要对向双方");
    EFFECT_ARG_GUARD(chance >= 0 && chance <= 100 && is_valid_abnormal_status_id(anomaly),
                     1321, args, "概率0..100及有效异常码");
    if (!g_core || !g_core->clear_stat_drops || !g_core->clear_stat_boosts
        || !g_core->apply_anomaly_checked) return EffectResult::kOk;

    const int cleared_drops = g_core->clear_stat_drops(ctx, owner);
    const int cleared_boosts = g_core->clear_stat_boosts(ctx, target);
    if (cleared_drops > 0 || cleared_boosts > 0) {
        (void)g_core->apply_anomaly_checked(ctx, target, anomaly, random_anomaly_duration(),
                                          owner, chance, ChanceSource::Skill);
    }
    return EffectResult::kOk;
}
}  // namespace

SKILL_EFFECT(1321, effect_1321_dual_clear_anomaly)
