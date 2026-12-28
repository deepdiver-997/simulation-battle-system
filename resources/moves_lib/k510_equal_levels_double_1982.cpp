// K510 · 1982（零参）：“双方6项能力等级状态全部相同时造成的攻击伤害翻倍”。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets （2026-11-24 本区只读SQLite）。
// 双表切片：36588=[1982][]；36928=[1982,1177,1225]→[]/[]/[3]；
// 38395=[1982,1133,1145]→[]/[1,100]/[1]。side_effect.arg_count与args_num一致。
// 三查及逐链证据 build/k510-valid/db-evidence.json：无既有注册/内核硬编码/custom路由。
//
// 同措辞1133的逐槽“相同”判据：读ability_levels本体，含命中共六槽，0==0也算；
// 不是六槽内部全相同、都零、总和/符号形态相同，更不是数值属性相同。
// 〔源: resources/moves_lib/d5_D8.cpp:37-41〕
// view_levels是“视强为弱”等公式读面，并不改变真实等级；条件不读此视图。
// 〔源: include/fsm/battleWorkspace.h:308-310〕
// SKILL_EFFECT按链序采样一次；36928后继1177/38395后继1145不回溯改变本次门。
// 〔源: resources/moves_lib/j_boost_double_mirror.cpp:54-59〕
// 〔源: resources/moves_lib/j_allstats_ppzero.cpp:55-56〕
//
// 倍率口径：社区机制文 https://www.bilibili.com/opus/929069905120067602 §3
// 明说“伤害翻n倍”独立乘区（主区reference/scrape/out/all_posts_final.jsonl:352）。
// 该文不是1982专属官方对拍，且也警告旧描述有例外；不能把旧族+100惯例当已证叠层。
// 在树921“攻击伤害为N倍”用DETECT独立乘法+一次性闸，本单沿此兼容相位；
// 不写威力、不并入通用AMP、不抢四槽extra空间，不改旧776/1178等加算实现。
// 〔源: resources/moves_lib/j_prob_mult_seal_attr.cpp:72-90〕
// 类别AMP：倍伤不是防御检测，不应被“挡伤失效”抑制。
// 〔源: include/effects/damage_pipeline.h:64-74〕
// guard round+skill_use_seq+consumed：只改这一次对目标的正常红伤，不跨攻击/回合/阵营。
// 管线条目换宠epoch失效；消费后的闭包惰性驻留但无有效增益，无票/窗/storage显示债。
// 〔源: include/fsm/battleContext.h:1343-1353〕
// 正常倍伤后仍受FINAL_CORRECT/伤害落地护盾等；缺少1982专属CAP/BLOCK相对时点实测，
// 不宣称任意全部层叠后的HP实扣精确×2。场景8990锁本单兼容边界与+50通用AMP差分。

#include "common.h"
#include <numerical-calculation/calculation.h>

namespace {
EffectResult effect_1982_equal_levels_double(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 1982, args, "需要ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 2, 1982, args,
                     "1982布局=[owner,target]，无官方参数");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target == 1 - owner, 1982, args,
                     "需要对向双方");
    if (!executed_skill_is_attack(ctx, owner)) return EffectResult::kOk;
    for (int slot = 0; slot < BattleContext::kAbilityLevelSlotCount; ++slot) {
        if (ctx->ability_levels[owner][slot] != ctx->ability_levels[target][slot]) {
            return EffectResult::kOk;
        }
    }
    const int round = ctx->roundCount;
    const auto use_seq = ctx->skill_use_seq[owner];
    // 回调只按值携带标量；克隆各自保存 consumed，不共享消费状态。
    ctx->register_damage_effect(
        DamagePhase::DETECT, owner, DamageEffectCategory::AMP,
        [owner, target, round, use_seq, consumed = false](BattleContext* c, int bucket_owner) mutable {
            if (!c || consumed || bucket_owner != owner || c->roundCount != round
                || c->skill_use_seq[owner] != use_seq) return;
            auto& d = c->resolvedDamage;
            if (d.attackerId != owner || d.defenderId != target || !d.isRed
                || d.isFixed || d.isTrueDamage) return;
            consumed = true;
            if (d.final > 0) d.final = checked_pct_mul(d.final, 100, "effect_1982");
        }, EffectScope::ON_STAGE, BattleCallbackCopy::Audited);
    return EffectResult::kOk;
}
}  // namespace

// INPUT克隆也审计技能节点；处理器只读本局参数/等级，并挂按值复制的管线回调。
SKILL_EFFECT_AUDITED(1982, effect_1982_equal_levels_double)
