// K505 · 2124：条件提高伤害翻倍概率（一次性命中效果）。
// 短句锚点："自身处于能力提升状态或对手处于能力下降状态时概率翻倍"。
// 数据出处 https://github.com/SeerAPI/seer-unity-assets ，2026-11-24 本区私库只读现查：
// effect_info.args_num / side_effect.arg_count = 1/1；全链双表切片零剩余：
// 37194 = 836[1]/2124[50]/1867[4]/939[3]；37508 = 72[]/2124[50]；
// 37797 = 2124[50]（纯载体）。friend 链无2124。无同文模板、custom 四表无行，
// src/include 无同号分流，跨 worktree 无注册、db_patches 无拆分/退役命中；
// soul 同号仅 effect_icon1729/pet4517 的异义数据，无运行时注册，本单不占 storage。
// 派发提到4399的灰心冲击/俗手误事旁证，但未提供可核验直链；本次不冒充网页复核或实测。
//
// 门 = ability_levels 六槽存储面任一自身>0 OR 任一对手<0；不是净和、全槽、
// 不是自身负槽/对手正槽。两门同中仍只把概率乘二一次，不是伤害四倍或多掷一次。
// 读面沿1555/2171的存储面判据，时点为本刀 SKILL_EFFECT 现场，而非选择/回合首快照。
// 〔源: resources/moves_lib/k501_pp_gate_and_chance_double.cpp:93-100〕
// 默认 HIT 分支 + SKILL_EFFECT：miss/被盔不进入，命中效果失效由装配层剥离。
// 〔源: src/entities/skills.cpp:194〕〔源: src/entities/skills.cpp:290-291〕
// 〔源: src/entities/skills.cpp:1257-1260〕
//
// 红伤目标的通道选择遵 K505 派发及1710已落地契约，不从"伤害"二字猜AMP：
// 掷中沿1710将当前 SkillView ×2并置 rewritten，由伤害相位重算红伤；不是静态
// skill.power赋值，不是一般百分比增伤AMP（后者仅修改damage_add_pct且不触发重算）。
// 因而这里"伤害翻倍"是1710同族的引擎建模，不能宣称最终HP扣减恒为对照两倍：
// 公式有+2、独立伤害浮动、等级及破防等因素。场景锁视图/rewritten/红伤公式带，
// 并以已有AMP背景差分锁住管道；未做官方实盘验证，不扩大为所有伤害翻倍。
// 〔源: resources/moves_lib/k501_pp_gate_and_chance_double.cpp:166-201〕
// 〔源: include/fsm/battleWorkspace.h:68-89〕
// 〔源: resources/moves_lib/common.h:257-267〕
// 概率沿语义百分比入口（0 与 >=100 短路不耗 RNG）；ChanceTag 只有 AnomalyAttach，
// 此处不加概率种类、不走异常申报、不造storage审计槽。
// 〔源: include/effects/rule_center.h:100-101〕
// 一次性无驻留窗/票/印记，显示不造空描述；场景核fullstate无2124驻留状态。
// 〔源: docs/07-工具与测试/效果显示gate规范.md:39〕

#include "common.h"

#include <limits>
#include <numerical-calculation/calculation.h>

namespace {

EffectResult effect_2124_conditional_chance_double(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 2124, args, "需要 ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 3, 2124, args,
                     "2124 布局=[owner,target,概率%]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int percent = args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target == 1 - owner, 2124, args,
                     "需要 owner/target 为对向双方");
    EFFECT_ARG_GUARD(percent >= 0 && percent <= std::numeric_limits<int>::max() / 2, 2124, args,
                     "需要概率非负且翻倍不溢出");
    if (!executed_skill_is_attack(ctx, owner)) return EffectResult::kOk;
    auto& view = ctx->ws.skill_power_view[owner];
    if (view.value < 0) return EffectResult::kOk;  // -1未物化；0为合法值仍消费概率。

    bool own_boost = false;
    bool foe_drop = false;
    for (int stat = 0; stat < 6; ++stat) {
        own_boost = own_boost || ctx->ability_levels[owner][stat] > 0;
        foe_drop = foe_drop || ctx->ability_levels[target][stat] < 0;
    }
    const int effective = (own_boost || foe_drop) ? percent * 2 : percent;
    if (roll_skill_percent(*ctx, 2124, 0, owner, target, effective)) {
        view = checked_pct_mul(view.value, 100, "effect_2124");
    }
    return EffectResult::kOk;
}

}  // namespace

SKILL_EFFECT(2124, effect_2124_conditional_chance_double)
