// K508 / effect 2222：对手体力为满时造成伤害提升{0}%（args_num=1）。
// 数据源 https://github.com/SeerAPI/seer-unity-assets ，2026-11-24 本区只读 SQLite 核验。
// 三载体的2222切片：37563=[150]、38148=[20]、38623=[100]，无程序/覆盖/选择期路由。
// 37563为纯链；38148的2359/1640未实现，本单不顺带补兄弟效果。
//
// HP读面：getPet(target).hp 是当前HP，numericalBase[HP]才是上限，复用max_hp_of。
// 〔源: resources/moves_lib/common.h:307-315〕
// 施放期条件增伤沿488/1525：在本节点执行时采样，不在选择期缓存，也不等红伤后判门。
// 〔源: resources/moves_lib/j_cond_output2.cpp:63-78〕
// 〔源: resources/moves_lib/j_full_hp_chance_amp.cpp:58-66〕
// 默认SKILL_EFFECT路由；无“额外”字样，写通用加法槽，由现有AMP消费，不改威力视图。
// 〔源: src/entities/skills.cpp:193-194〕
// 〔源: src/fsm/battleContext.cpp:781-809〕
// 同链采样顺序是同族建模口径，尚无官方实盘证据：942先吸取会关门，815在后附粉
// 不追溯撤销本节点已采样的增幅。红伤/粉伤分开，815本身不吃本增幅。
// 真实FSM锁定场景：test/scenario/scenario_8970_k508.cpp；一次性无buff/票/storage。

#include "common.h"

namespace {
EffectResult effect_2222_foe_full_hp_damage_amp(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 2222, args, "需要 ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 3, 2222, args,
                     "2222 布局=[owner,target,提升百分点]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int pct = args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target >= 0 && target <= 1 && owner != target,
                     2222, args, "需要互异 owner/target ∈ {0,1}");
    // 行参在位即消费；显式0或负数为关闸，不退回37563的150%。
    if (pct <= 0) {
        return EffectResult::kOk;
    }
    if (ctx->getPet(target).hp() == max_hp_of(ctx, target)) {
        ctx->ws.damage_add_pct[owner] += static_cast<float>(pct);
    }
    return EffectResult::kOk;
}
}  // namespace

SKILL_EFFECT(2222, effect_2222_foe_full_hp_damage_amp)
