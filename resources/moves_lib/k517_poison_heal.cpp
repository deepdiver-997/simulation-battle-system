// K517 · effect 145：攻击中毒的对手时，自身恢复1/{0}最大体力值。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets （本地双表独立核验）：
// effect_info.args_num = side_effect.arg_count = 1；全部载体12666/15086均为[145]/[3]。
// 沿1093/554等条件回血的普通HIT→SKILL_EFFECT时点；未新增分流、事件桥或驻留窗。
// 〔源: src/entities/skills.cpp:193-195〕 〔源: src/entities/skills.cpp:290-292〕
// 精确查询对手Poison槽，使用CoreApi有效异常视图（含自然到期及虚拟无异常层）。
// 〔源: src/effects/core_api.cpp:166-180〕
// 回复仅走正式heal_amount原语的既有分数helper，吃封回血、修正和上限截断。
// 〔源: resources/moves_lib/common.h:318-327〕
// 〔源: src/primitives/battle_primitives.cpp:1486-1506〕
// 〔源: src/primitives/battle_primitives.cpp:1521-1532〕
// 口径边界：非官局实测。当前普通HIT路由需命中，护盾全挡仍执行；不以红伤>0为门。
// 这是同类既有时点的建模，非官方时序/护盾交互裁决；boss专属差异未实测。
// 场景：scenario_9060_k517_poison_heal.cpp；无额外票、plugin_storage或跨回合回调。

#include "common.h"
#include <abnormal-system/abnormal-types.h>

namespace {
EffectResult poison_heal_145(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 145, args, "需要ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 3, 145, args,
                     "145布局=[owner,target,denom]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int denom = args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target >= 0 && target <= 1 && owner != target,
                     145, args, "需要不同的合法双方");
    if (denom <= 0 || !g_core || !g_core->has_active_anomaly) {
        return EffectResult::kOk;
    }
    if (!g_core->has_active_anomaly(ctx, target, static_cast<int>(AbnormalStatusId::Poison))) {
        return EffectResult::kOk;
    }
    (void)heal_max_hp_fraction(ctx, owner, denom);
    return EffectResult::kOk;
}
}  // namespace

SKILL_EFFECT(145, poison_heal_145)
