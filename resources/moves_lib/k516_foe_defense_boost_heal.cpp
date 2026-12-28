// K516 · 510：对手物防能力提升时，恢复自身固定点数。
// 模板锚点："当对手处于防御能力提升时，恢复{0}点体力值"。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets ，2026-11-24 本区只读核验：
// effect_info.args_num=side_effect.arg_count=1；全部载体14650/17007均[510]/[200]，
// analyze=iconHit；无自定义program/override/selection，唯一普通SKILL_EFFECT注册。
// "防御"是单项物防，不是"双防"、任意正等级或面板数值；官方防御码1与引擎槽2不同。
// 〔源: resources/moves_lib/k475_anomaly_cond_stat_change.cpp:33-38〕
// 〔源: include/fsm/battleContext.h:409-413〕
// 默认HIT的SKILL_EFFECT节点同步读对手等级本体；miss/无效由装配分支挡住。
// 〔源: src/entities/skills.cpp:193-195〕〔源: src/entities/skills.cpp:213-218〕
// 〔源: src/entities/skills.cpp:1255-1263〕
// 固定量走正式heal_amount：封回血、修正、钳满与恢复事件均由原语负责；不裸写HP，
// 不乘提升段数、不做百分比/伤害比例转换，不挂窗口/监听/storage。非正行参关闭子句。
// 〔源: src/primitives/battle_primitives.cpp:1486-1495〕
// 〔源: src/primitives/battle_primitives.cpp:1513-1532〕
// 〔源: src/primitives/battle_primitives.cpp:1552-1557〕
// 场景9050验证上述模板+现有内核契约；不是官方对局实测或录像认证。
#include "common.h"

namespace {
EffectResult effect_510_foe_defense_boost_heal(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 510, args, "需要ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 3, 510, args,
                     "510布局=[owner,target,固定恢复量]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int amount = args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target >= 0 && target <= 1
                     && owner != target, 510, args, "需要合法对立双方");
    constexpr int kDefense = static_cast<int>(NumericalPropertyIndex::DEFENSE);
    if (amount <= 0 || ctx->ability_levels[target][kDefense] <= 0) {
        return EffectResult::kOk;
    }
    if (g_core && g_core->heal_amount) {
        (void)g_core->heal_amount(ctx, owner, amount);
    }
    return EffectResult::kOk;
}
} // namespace

SKILL_EFFECT(510, effect_510_foe_defense_boost_heal)
