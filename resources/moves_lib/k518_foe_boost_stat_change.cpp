// K518 · 437：对手有任意能力提升时，按官方槽码和有符号增量修改其等级。
// 模板锚点："若对手处于能力提升状态，则对手{0}等级{1}"。
// 数据 https://github.com/SeerAPI/seer-unity-assets ，2026-11-24 本区只读双表：
// args_num=arg_count=2，全部载体13637=[1,-1]、14076=[1,-2]、14201=[5,-2]，均纯链。
// 三技能逐项互证（防御-1、防御-2、命中-2），非官方对局实测：
// https://wiki.biligame.com/seer/技能:13637
// https://wiki.biligame.com/seer/技能:14076
// https://wiki.biligame.com/seer/技能:14201
// 官方六槽码与引擎下标不同：{0,2,1,3,4,5}；门为对手本体六槽任一>0，非指定槽>0。
// 〔源: resources/moves_lib/k431_duishou_tisheng_pool.cpp:133-151〕
// 〔源: include/fsm/battleContext.h:409-413〕
// {1}保留符号；负数是正常弱化，正式stat_drop负责免弱/附加禁令/-6钳制，正数才stat_change。
// stat_drop接收正magnitude只是API适配，绝不是把官方负增量反读为强化；不裸写等级/视图。
// 〔源: include/plugin/core_api.h:77-84〕
// 〔源: resources/moves_lib/k431_duishou_tisheng_pool.cpp:260-278〕
// 默认HIT / SKILL_EFFECT同步现判，不挂窗、票、监听或storage；miss/失效由装配层挡住。
// 〔源: src/entities/skills.cpp:193-195〕〔源: src/entities/skills.cpp:213-218〕
// 〔源: src/entities/skills.cpp:1255-1263〕〔源: src/entities/skills.cpp:1276-1289〕
#include "common.h"
#include <limits>

namespace {
constexpr int kOfficialStatToSlot[6] = {0, 2, 1, 3, 4, 5};

bool foe_has_boost(const BattleContext* ctx, int target) {
    for (int slot = 0; slot < BattleContext::kAbilityLevelSlotCount; ++slot) {
        if (ctx->ability_levels[target][slot] > 0) return true;
    }
    return false;
}

EffectResult effect_437_foe_boost_stat_change(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 437, args, "需要ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 4, 437, args,
                     "437布局=[owner,target,官方槽码,有符号增量]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int code = args.int_args[2];
    const int delta = args.int_args[3];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target >= 0 && target <= 1
                     && owner != target, 437, args, "需要合法对立双方");
    EFFECT_ARG_GUARD(code >= 0 && code < 6, 437, args, "官方槽码须为0..5");
    EFFECT_ARG_GUARD(delta != std::numeric_limits<int>::min(), 437, args,
                     "变化量须能安全转换为弱化量");
    if (delta == 0 || ctx->getPet(target).hp() <= 0 || !foe_has_boost(ctx, target)) {
        return EffectResult::kOk;
    }
    const int slot = kOfficialStatToSlot[code];
    if (delta < 0) {
        if (g_core && g_core->stat_drop) {
            (void)g_core->stat_drop(ctx, target, slot, -delta, owner);
        }
    } else if (g_core && g_core->stat_change) {
        (void)g_core->stat_change(ctx, target, slot, delta);
    }
    return EffectResult::kOk;
}
} // namespace

SKILL_EFFECT(437, effect_437_foe_boost_stat_change)
