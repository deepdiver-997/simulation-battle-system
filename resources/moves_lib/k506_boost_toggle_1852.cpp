// K506 / effect 1852：无提升时全属性+{0}，有提升时只清自身正等级。
// 模板/参数事实：2026-11-24 私有只读库 effect_info.args_num=side_effect.arg_count=1；
// 三载体 28501 / 29463 / 36092 的本段均为 [1]，不补默认参数。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets
// 交叉来源 https://news.4399.com/gonglue/seer/tujian/988141.htm （歼灭协议）
//          https://news.4399.com/gonglue/seer/tujian/969281.htm （统御·决战时刻）
//
// 判门在本效果执行时取六槽本体的任一 >0，而非选择期/回合初快照；29463 前驱 907
// 可先把负级反转成提升。分支只选一次：新升出的正级不会立刻再清，清后也不补升。
// 28501 前驱 1389 可消费同链自清产生的 LOST 事件，不在插件里伪造/重放事件。
// 默认 HIT + SKILL_EFFECT 路由已满足，不新增时点/回调/驻留显示状态。
// 〔源: src/entities/skills.cpp:29-35,193-195,290-292〕
// 〔源: resources/moves_lib/mistike_skills.cpp:683-709〕
// 〔源: resources/moves_lib/k454_boost_lost_freeze_window.cpp:140-161〕
// 清强沿 1113 的正式原语，保留负级、遵守 STAT_CLEAR、同步视图并成功时发 LOST；
// 升级沿 all_stats_up/stat_change，包含命中并遵守 STAT_BOOST。这里仅只读判门。
// 〔源: resources/moves_lib/batch_b_skills.cpp:2666-2677〕
// 〔源: resources/moves_lib/common.h:140-153〕
// 〔源: src/primitives/battle_primitives.cpp:1440-1463,1579-1604〕

#include "common.h"

namespace {
EffectResult effect_1852_boost_toggle(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 1852, args, "需要 ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 3, 1852, args,
                     "1852 布局=[owner,target,提升等级]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int delta = args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target >= 0 && target <= 1
                         && owner != target,
                     1852, args, "需要双方 side");
    EFFECT_ARG_GUARD(delta >= 0, 1852, args, "提升等级不可为负；零档不替换成默认值");
    if (!g_core) return EffectResult::kOk;

    bool boosted = false;
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        boosted = boosted || ctx->ability_levels[owner][stat] > 0;
    }
    if (boosted) {
        if (g_core->clear_stat_boosts) {
            (void)g_core->clear_stat_boosts(ctx, owner);
        }
    } else {
        all_stats_up(ctx, owner, delta);
    }
    return EffectResult::kOk;
}
}  // namespace

SKILL_EFFECT(1852, effect_1852_boost_toggle)
