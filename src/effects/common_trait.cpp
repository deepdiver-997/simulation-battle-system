#include <effects/common_trait_effects.h>

#include <numerical-calculation/calculation.h>   // checked_pct_mul（乘区溢出响亮报错）

#include <limits>
#include <stdexcept>

#include <effects/trait_state.h>
#include <entities/skills.h>
#include <fsm/battleContext.h>
#include <primitives/battle_primitives.h>

// ═══════════════════════════════════════════════════════════════════════════
// 通用特性（new_se stat=1）行为层。
//
// 安装形态与 install_default_* 一致：TEAM 绑定的常驻管线条目，**每方一个**，
// 回调里经 `effective_common_trait` 实时读**当前登场精灵**的生效特性——
// 切换/死亡天然正确（trait 没有就不做事），不需要 per-switch 重装。
// 查询/抑制/复制的可编程入口在 battleContext.h（TraitState 运行时层）。
//
// 机制口径（赛学必修6《精灵特性》+ 用户 2026-09-15/16 两轮实测拍板）：
//   - 瞬杀 **0-5 星统一 = 归零秒杀**（游戏更新后没有红伤修正了，星级只差触发概率）：
//     红伤结算完之后，经 `force_hp_to_zero` 原语强制对手体力归零。原语是秒杀族统一口子：
//     每次调用 emit EVENT_HP_TO_ZERO（blocked=是否被短路）；目标方"秒杀转化"标记或
//     来源方瞬杀特性被抑制 → 短路（咤克斯咒怨 +1 仍收得到事件）。犀牛回血挂
//     EVENT_TAKE_DAMAGE（drain 在状态桶之后）→ 回血晚于归零 → 高伤+瞬杀同时触发犀牛不死。
//   - 坚硬：靠前的乘法减伤，非通用减伤区、早于保底（L254），只免红伤；数值用语料修正表
//     （trait_hardness_pct，不读 DB args——官方读数错误）。
//   - 精神：特殊攻击伤害 +n%，非通用增伤 → 乘法（AMP_EXTRA 阶段），按 ws.skill_type_view 门控。
// ═══════════════════════════════════════════════════════════════════════════

namespace {

// These IDs distinguish independent trials of the same TraitKind, not casts or traits' DB rows.
enum class TraitChanceSubsite {
    Proc = 1,
    PoisonDuration = 2,
    CopiedPoisonProc = 3,
    CopiedPoisonDuration = 4,
};

ChancePoint trait_chance(TraitKind kind, TraitChanceSubsite subsite, int actor, int target) {
    return chance_site(ChanceSiteKind::Trait, static_cast<int>(kind),
                       static_cast<int>(subsite), actor, target);
}

// 本次管线是否对应"攻击技能命中"的结算（瞬杀两变体的公共门）：
// 命中（HIT）才触发；miss/被封/命中失效都到不了管线（SKILL_INVALID 早退）或在此拦下。
bool instant_kill_gate(const BattleContext* ctx, int attacker_id) {
    if (ctx->ws.skill_exec_result[attacker_id] != SkillExecResult::HIT) {
        return false;   // 必修6：瞬杀需要攻击技能命中才能触发（0 星口径同，用户拍板）
    }
    if (ctx->ws.skill_type_view[attacker_id] == static_cast<int>(SkillType::Attribute)) {
        return false;   // 「进攻类技能」：物理/特殊可以，属性技能不行
    }
    return true;
}

//---- 瞬杀 0-5 星：红伤落地后的归零秒杀（钩位见 trait_instant_kill_zero_hook）----
// （旧"0 星红伤拉高"口径已废——游戏更新后 0-5 星统一为秒杀效果；TRAIT_REPLACE 阶段
//   已从管线移除，kOrder 常量恢复 11 阶段。）

//---- 坚硬：靠前的乘法减伤（REDUCE_TRAIT 阶段）----
void install_hardness(BattleContext* ctx, int owner) {
    ctx->register_default_damage_effect(
        DamagePhase::REDUCE_TRAIT,
        owner,
        DamageEffectCategory::MITIGATE,   // 减伤：不被"挡伤失效"无视（官方口径同减伤区）
        [](BattleContext* c, int bucket_owner) {
            DamageSnapshot& damage = c->resolvedDamage;
            if (damage.defenderId != bucket_owner) {
                return;   // 减伤从"承受方"的桶读
            }
            if (!damage.isRed || damage.final <= 0) {
                return;   // 只免红伤（必修6：坚硬只能免减攻击伤害）
            }
            const std::optional<EffectiveTrait> trait =
                c->effective_common_trait(bucket_owner, TraitKind::Hardness);
            if (!trait) {
                return;
            }
            const int pct = trait_hardness_pct(trait->star_level);
            if (pct <= 0) {
                return;
            }
            damage.final = checked_pct_mul(damage.final, -pct, "common_trait 坚硬");   // 乘法（非通用减伤区）
        }, BattleCallbackCopy::Audited);
}

//---- 精神：特殊攻击伤害 +n%（AMP_EXTRA 阶段，非通用增伤·乘法）----
void install_spirit(BattleContext* ctx, int owner) {
    ctx->register_default_damage_effect(
        DamagePhase::AMP_EXTRA,
        owner,
        DamageEffectCategory::AMP,
        [](BattleContext* c, int bucket_owner) {
            DamageSnapshot& damage = c->resolvedDamage;
            if (damage.attackerId != bucket_owner) {
                return;   // 增伤从"攻击方"的桶读
            }
            if (damage.final <= 0) {
                return;
            }
            const std::optional<EffectiveTrait> trait =
                c->effective_common_trait(bucket_owner, TraitKind::Spirit);
            if (!trait) {
                return;   // 先查特性（早退），再查技能类别
            }
            // 类别门控**读 args[0]**（官方类别码 1=物理=强袭 / 2=特殊=精神），
            // 经 trait_skill_type_from_official_code 换算成引擎 SkillType 再比
            //（⚠️ 两套码不同：官方 1/2/4 vs 引擎 0/1/2；早年硬编码"只认特殊"会让强袭失效）。
            const int view_type = c->ws.skill_type_view[bucket_owner];
            if (trait->any_attack_type) {
                // 天女式复制升级：不区分物理/特殊，但**仍限攻击技能**（属性技能不触发）
                if (view_type == static_cast<int>(SkillType::Attribute)) {
                    return;
                }
            } else if (view_type != trait_skill_type_from_official_code(trait->args[0])) {
                return;   // 「物理攻击」吃强袭、「特殊攻击」吃精神，互不串门
            }
            if (trait->args[1] == 0) {
                return;
            }
            damage.final = checked_pct_mul(damage.final, trait->args[1], "common_trait 精神/强袭");
        }, BattleCallbackCopy::Audited);
}

//---- 单属性增伤 15 个（叶绿/流水/…/威严）：AMP_EXTRA 阶段 · 非通用增伤·乘法 ----
// 必修6："某单属性技能造成的伤害额外提升 n%"、"对指定单属性有效，**双属性无效**"。
// 参数：args[0]=官方属性 id（同 skill_types.id 与 Skills::element），args[1]=增伤百分点。
// ⚠️ 未建模的官方怪癖：该增伤"时点过于靠前"，**会被变威力效果覆盖重写**（必修6 ①）——
//    变威力二次结算会丢弃它，待有真实需求时再按"重算不施加"补。
void install_single_element_amp(BattleContext* ctx, int owner) {
    ctx->register_default_damage_effect(
        DamagePhase::AMP_EXTRA,
        owner,
        DamageEffectCategory::AMP,
        [](BattleContext* c, int bucket_owner) {
            DamageSnapshot& damage = c->resolvedDamage;
            if (damage.attackerId != bucket_owner) {
                return;   // 增伤从"攻击方"的桶读
            }
            if (damage.final <= 0) {
                return;
            }
            const std::optional<EffectiveTrait> trait =
                c->effective_common_trait(bucket_owner, TraitKind::SingleElementAmp);
            if (!trait || trait->args[1] <= 0) {
                return;   // 先查特性（早退，不给无毒特性者增加行为）
            }
            // 单属性门：技能必须是**单一属性**，且首属性 = 特性指定属性
            if (c->ws.skill_element_view[bucket_owner][0] != trait->args[0]) {
                return;
            }
            if (c->ws.skill_element_view[bucket_owner][1] != 0) {
                return;   // 双属性技能无效（必修6）
            }
            damage.final = checked_pct_mul(damage.final, trait->args[1], "common_trait 单属性增伤");   // 乘法（非通用增伤）
        }, BattleCallbackCopy::Audited);
}

//---- 免爆（Eid 64/150）：BLOCK 阶段 · **对暴击的挡伤** ----
// ⚠️ 必修6 修正了望文生义："免爆实际为**当回合免疫受到的暴击伤害**（对暴击进行一个挡伤效果），
//    而不是降低暴击概率" → 不是改暴击率，是在伤害落地的挡伤位把这次**暴击伤害**归零。
// 落点 BLOCK：与"免疫下1次攻击伤害"同阶段（唯一的归零位）。
void install_crit_immunity(BattleContext* ctx, int owner) {
    ctx->register_default_damage_effect(
        DamagePhase::BLOCK,
        owner,
        DamageEffectCategory::MITIGATE,
        [](BattleContext* c, int bucket_owner) {
            DamageSnapshot& damage = c->resolvedDamage;
            if (damage.defenderId != bucket_owner) {
                return;   // 挡伤从"承受方"的桶读
            }
            if (!damage.isCrit || damage.final <= 0) {
                return;   // 只对**暴击**伤害挡（非暴击照常）
            }
            const std::optional<EffectiveTrait> trait =
                c->effective_common_trait(bucket_owner, TraitKind::CritImmunity);
            if (!trait) {
                return;   // 先查特性（早退）——⚠️ rand 只在此后消耗
            }
            if (!trait_proc_roll(*trait, *c, bucket_owner, bucket_owner)) {
                return;
            }
            damage.final = 0;   // 挡下本次暴击伤害
        }, BattleCallbackCopy::Audited);
}

//---- 吸收（Eid 60）：REDUCE_FLAT 阶段 · 点数减伤 ----
// 必修6："受到攻击时 m% 几率使受到的伤害降低 n 点"、"减伤属于**减少裸伤**效果"；
// 点数减伤是官方减伤区第一位（先扣点数、再算百分比）。
void install_absorb(BattleContext* ctx, int owner) {
    ctx->register_default_damage_effect(
        DamagePhase::REDUCE_FLAT,
        owner,
        DamageEffectCategory::MITIGATE,
        [](BattleContext* c, int bucket_owner) {
            DamageSnapshot& damage = c->resolvedDamage;
            if (damage.defenderId != bucket_owner) {
                return;   // 减伤从"承受方"的桶读
            }
            if (!damage.isRed || damage.final <= 0) {
                return;   // 只免红伤（"使受到的伤害降低"=攻击伤害）
            }
            const std::optional<EffectiveTrait> trait =
                c->effective_common_trait(bucket_owner, TraitKind::Absorb);
            if (!trait || trait->args[1] <= 0) {
                return;   // 先查特性（早退）——⚠️ rand 只在此后消耗
            }
            if (!trait_proc_roll(*trait, *c, bucket_owner, bucket_owner)) {
                return;
            }
            damage.final = std::max(0, damage.final - trait->args[1]);
        }, BattleCallbackCopy::Audited);
}

}  // namespace

bool trait_proc_roll(const EffectiveTrait& t, BattleContext& ctx, int actor, int target) {
    // 虚无不吃必发（必修6 ③），但仍保留概率覆写（开工文档 §三.11）。必发先于亮节降零。
    if (t.proc_forced && t.kind != TraitKind::VoidDodge) {
        return true;
    }
    const int permille = trait_proc_permille(t);
    if (t.proc_zeroed_le50 && permille > 0 && permille <= 500) {
        return false;
    }
    if (permille <= 0 || permille >= 1000) {
        return permille >= 1000;   // 两个端点均不消耗随机数
    }
    return ctx.roll_legacy_gate(permille, 1000,
                                trait_chance(t.kind, TraitChanceSubsite::Proc, actor, target),
                                ChanceSingleton::SkipDraw);
}

//---- 被动属性降低 5 个（反抗/反驳/忽略/草率/慌张，Eid 34）----
// "受到**特殊攻击**时有 n% 使对方 m 降低 1 个等级"。钩位：ON_SKILL_HIT（同上，需命中）。
// ⚠️ args[0] 是**官方能力码**，与引擎 stat 索引不同序 → 必过 trait_stat_index_from_code
//    （依据 DB intro：`34|1 5|反驳|…使对方**防御**降低1个等级` —— 透传会把防御/特攻互换）。
// ⚠️ 走 `stat_drop`：这是"对手施予的弱化" → 查免弱 STAT_DROP（必修6 ① 也提到面对免弱精灵
//    无法正常赋予）。
void trait_passive_stat_drop_hook(BattleContext* ctx, int attacker_id) {
    if (!ctx || attacker_id < 0 || attacker_id > 1) {
        return;
    }
    if (ctx->ws.skill_exec_result[attacker_id] != SkillExecResult::HIT) {
        return;   // 需要这次攻击命中
    }
    if (ctx->ws.skill_type_view[attacker_id] != static_cast<int>(SkillType::Special)) {
        return;   // "受到**特殊攻击**时"——只认特攻
    }
    const int defender_id = 1 - attacker_id;
    const EffectiveTrait& def_own = ctx->trait_state_[defender_id].own;
    if (def_own.kind != TraitKind::PassiveStatDrop
        || ctx->is_trait_suppressed(defender_id, def_own.kind)) {
        return;
    }
    const int stat = trait_stat_index_from_code(def_own.args[0]);
    if (stat < 0 || !trait_proc_roll(def_own, *ctx, defender_id, attacker_id)) {
        return;   // ⚠️ rand 只在特性确在时消耗
    }
    (void)stat_drop(ctx, attacker_id, stat, 1, defender_id);   // 使**对方**降 1 级（施加方=特性持有方）
}

//---- 被动属性提升 5 个（反击/抵抗/反攻/坚韧/借风，Eid 35）----
// "受到**任何攻击**时有 n% 使**自身** m 提升 1 个等级"。钩位：BEFORE_SKILL_HIT——
// 必修6 ①："在技能**命中时之前**赋予能力提升，因此会被对方一些技能带有消强/吸强/反强补偿
// 影响"（先赋予、后挨打，对方才能消掉它）。
// 必修6 ②："**属性技能可以触发**该特性" → **不按技能类别门控**（也不要求命中：赋予发生在
// 命中判定之前）。⚠️ 属**自身增益** → 走 stat_change（不查免弱，与 PassiveStatDrop 相对）。
void trait_pre_hit_stat_boost_hook(BattleContext* ctx, int actor_id) {
    if (!ctx || actor_id < 0 || actor_id > 1) {
        return;
    }
    // "受到攻击"= 对方出手，故读**被攻击方**（非出手方）的登场特性槽
    const int defender_id = 1 - actor_id;
    const EffectiveTrait& def_own = ctx->trait_state_[defender_id].own;
    if (def_own.kind != TraitKind::PassiveStatBoost
        || ctx->is_trait_suppressed(defender_id, def_own.kind)) {
        return;
    }
    const int stat = trait_stat_index_from_code(def_own.args[0]);
    if (stat < 0 || !trait_proc_roll(def_own, *ctx, defender_id, defender_id)) {
        return;   // ⚠️ rand 只在特性确在时消耗
    }
    (void)stat_change(ctx, defender_id, stat, 1);   // 使**自身**升 1 级
}


//---- 顽强（Eid 31/147）/ 回神（Eid 33/148）：致死存活 ----
// 钩位：finish_attack_damage 里**瞬杀归零之后**（用户 2026-09-16："看先后顺序定实际效果，
// 不要动不动就短路"）→ 先归零、再判定留存/回满。
// 必修6 口径：①仅**战斗阶段**触发（回合结束后的致死伤害直接击杀）——本钩只挂在攻击伤害
// 出口，回合结束的粉/真伤路径不经过，天然满足；②"强制残留体力，**不受削续航影响**"
// → 不走 heal；顽强是存活地板，回神的回满只受强封回血拦截。③两者"0 体力也可以触发"。
void trait_survive_lethal_hook(BattleContext* ctx, int defender_id) {
    if (!ctx || defender_id < 0 || defender_id > 1) {
        return;
    }
    // 本次攻击确实结算了伤害（防"对已倒地的目标再次进场"把尸体救活）
    if (ctx->resolvedDamage.defenderId != defender_id || ctx->resolvedDamage.final <= 0) {
        return;
    }
    ElfPet& defender = ctx->seerRobot[defender_id].elfPets[ctx->on_stage[defender_id]];
    const EffectiveTrait& own = ctx->trait_state_[defender_id].own;
    if (own.kind != TraitKind::Tenacious && own.kind != TraitKind::Revival) {
        return;
    }
    if (ctx->is_trait_suppressed(defender_id, own.kind)) {
        return;
    }
    if (own.kind == TraitKind::Tenacious) {
        // "受到**致死**攻击时"：本次伤害后体力已 ≤0 才判定
        if (defender.hp() > 0 || !trait_proc_roll(own, *ctx, defender_id, defender_id)) {
            return;   // ⚠️ rand 只在致死时消耗
        }
        defender.hp() = own.args[1] > 0 ? own.args[1] : 1;   // 余下 m 点（1/1/1/1/2/2）
        return;
    }
    // 回神："体力降低到 1/{args[0]} 时回满"（DB 分母恒为 8）
    const int denom = own.args[0] > 0 ? own.args[0] : 8;
    const int max_hp = defender.numericalBase[NumericalPropertyIndex::HP];
    if (max_hp <= 0 || defender.hp() > max_hp / denom) {
        return;
    }
    if (!trait_proc_roll(own, *ctx, defender_id, defender_id)) {
        return;
    }
    if (!ctx->is_heal_blocked_all(defender_id, ctx->on_stage[defender_id])) {
        defender.hp() = max_hp;   // 强封回血（HEAL_BLOCK_ALL）时回神不回满（星火口径）
    }
}

void install_common_trait_effects(BattleContext* ctx) {
    if (!ctx) {
        return;
    }
    for (int owner = 0; owner < 2; ++owner) {
        install_hardness(ctx, owner);
        install_spirit(ctx, owner);
        install_single_element_amp(ctx, owner);
        install_absorb(ctx, owner);
        install_crit_immunity(ctx, owner);
    }
}

void trait_instant_kill_zero_hook(BattleContext* ctx, int attacker_id) {
    if (!ctx || attacker_id < 0 || attacker_id > 1) {
        return;
    }
    if (!instant_kill_gate(ctx, attacker_id)) {
        return;
    }
    // 归零收口：目标已倒地就不重复归零；犀牛式回血挂 EVENT_TAKE_DAMAGE、事件 drain 在
    // 状态桶之后 → 回血晚于归零，高伤+瞬杀同时触发时犀牛最后仍满血（2026-09-15/16 口径）。
    const int defender_id = 1 - attacker_id;
    const auto try_force_zero = [&]() {
        ElfPet& defender = ctx->seerRobot[defender_id].elfPets[ctx->on_stage[defender_id]];
        if (defender.hp() <= 0) {
            return;
        }
        // 红伤已结算完（本钩位在 apply_resolved_damage 之后）→ 强制体力归零。
        (void)force_hp_to_zero(ctx, defender_id, attacker_id);
    };
    // 一次攻击**一次秒杀判定**（用户 2026-09-26 拍板：两段独立掷点"一次攻击判两次秒杀"
    // 太怪）——特性概率与技能效果附带概率（ws.instant_kill_permille_bonus，584 族写入）
    // **加法合并成同一个掷点**，命中即走一次 force_hp_to_zero：
    //   · 特性份额走 trait_proc_permille（含 proc_override 抬满）；
    //   · **亮节降零只零特性份额**（0<特性概率≤500‰ 被降零 → 特性份额记 0；
    //     技能份额不是特性掷点，不受降零）——与 trait_proc_roll 的必发>降零序一致；
    //   · proc_forced（天女式必发）仍只由特性份额触发；
    //   · 合计 ≥1000‰ 必发且不消耗 rand；合计 ≤0（双源皆无）直接返回不消耗 rand——
    //     既有场景（无 584）的随机序列零移位。
    // ⚠️ include_suppressed=true：瞬杀被抑制 ≠ 不触发——照常掷点、照常调原语，抑制表现
    //   为原语短路（不归零、事件 blocked=true，咤克斯咒怨照样 +1）。已知边缘：抑制的是
    //   "瞬杀特性"，合并掷点无法区分份额来源 → 持有被抑制特性+584 的攻击者，584 份额
    //   也会被原语一并短路（现实里需要抑制生产者才可达，见交接文档迁移提案）。
    int permille = ctx->ws.instant_kill_permille_bonus[attacker_id];
    bool forced = false;
    const std::optional<EffectiveTrait> trait =
        ctx->effective_common_trait(attacker_id, TraitKind::InstantKill,
                                    /*include_suppressed=*/true);
    if (trait) {
        const int base = trait_proc_permille(*trait);
        const bool zeroed =
            trait->proc_zeroed_le50 && base > 0 && base <= 500;
        permille += zeroed ? 0 : base;
        forced = trait->proc_forced;   // 天女式必发（瞬杀不是虚无，无豁免）
    }
    // ⚠️ forced（必发）优先于概率判定——老 trait_proc_roll 里 proc_forced 在 permille
    // 判定**之前**返回 true，0% 概率的必发特性照发（场景 055 K10 的守护点）。
    if (!forced) {
        if (permille <= 0) {
            return;
        }
        if (permille < 1000 && !ctx->roll_legacy_gate(
                permille, 1000,
                trait_chance(TraitKind::InstantKill, TraitChanceSubsite::Proc, attacker_id, defender_id),
                ChanceSingleton::SkipDraw)) {
            return;
        }
    }
    try_force_zero();
}

//---- 接触毒特性（静电/颤栗/火热/极寒 主动毒 + 带电/高热/冰冷/阴森 被动毒）----
// 钩位：BATTLE_FIRST/SECOND_ON_SKILL_HIT 的注册桶之后、技能效果结算（SKILL_EFFECT）之前
// ——必修6："需要（自身）技能命中才可以触发"；被盔技能 SKILL_INVALID（不计为命中，
// 必修3）时 handler 连注册桶一起跳过，钩子自然不触发。
//
// ⚠️ 只认**本体槽**（天女式复制毒不经特性节点——见 trait_state.h 的架构拍板：
// 复制毒走现代异常效果，由天女魂印自己注册效果到本时点、调 apply_anomaly）。
//---- 强攻(62)/强念(63)：**保底红伤**（用户 2026-09-17 口径）----
// 官方 desc"…有 n% 几率使伤害提高 m 点"；必修6 ② 只提到"miss 也可以扣除体力"，
// **用户实测口径更宽**："不管怎么样，只要触发了，一定会增加那么多点**红伤**——
// 正常命中、Miss、被盔/龙威、命中效果失效**都算**"。
//
// ⚠️ 为什么**不能**只放管线里（用户原本的设想）：`handle_*_AttackDamage` 在
// `allowAttackDamagePipeline == false`（miss / 被盔 / 龙威 / 封属）时**整段早退**，
// 伤害管线根本不跑；而"命中效果失效·白板"虽然跑管线，其伤害会在管线**之后**被
// `hit_invalid_zero_damage` 归零——两者都会吃掉管线内的加成。
// → 落点选**四个分支唯一的公共收口** `BATTLE_*_AFTER_ACTION`（ACTION_START 之后必到，
//   控制/切宠/用药等不执行技能的情形早在 ACTION_START 就跳走了），
//   在那里以**独立的一段红伤**结算 m 点（`deal_damage(NORMAL)`）：
//   · 正常命中：管线红伤 + m；
//   · miss / 被盔 / 龙威 / 封属：本次只有 m；
//   · 命中效果失效：管线伤害（或白板的 0）+ m。
// 既然是"保底"，就不并入管线、不吃该次攻击的增伤/减伤（被 100% 减伤压成 0 时照样给 m）。
void trait_extra_damage_hook(BattleContext* ctx, int attacker_id) {
    if (!ctx || attacker_id < 0 || attacker_id > 1) {
        return;
    }
    TraitKind want = TraitKind::None;
    const int skill_type = ctx->ws.skill_type_view[attacker_id];
    if (skill_type == static_cast<int>(SkillType::Physical)) {
        want = TraitKind::ExtraDamagePhysical;   // 强攻
    } else if (skill_type == static_cast<int>(SkillType::Special)) {
        want = TraitKind::ExtraDamageSpecial;    // 强念
    } else {
        return;   // 属性技能不参与
    }
    const std::optional<EffectiveTrait> trait = ctx->effective_common_trait(attacker_id, want);
    if (!trait || trait->args[1] <= 0) {
        return;   // 先查特性（早退）——⚠️ rand 只在此后消耗
    }
    const int defender_id = 1 - attacker_id;
    if (!trait_proc_roll(*trait, *ctx, attacker_id, defender_id)) {
        return;
    }
    if (ctx->getPet(defender_id).hp() <= 0) {
        return;
    }
    (void)deal_damage(ctx, defender_id, trait->args[1], DamageKind::NORMAL, attacker_id);
}

void trait_contact_poison_hook(BattleContext* ctx, int attacker_id) {
    if (!ctx || attacker_id < 0 || attacker_id > 1) {
        return;
    }
    if (ctx->ws.skill_exec_result[attacker_id] != SkillExecResult::HIT) {
        return;   // 必修6 ②③：需要技能命中（miss 不触发）
    }
    const int skill_type = ctx->ws.skill_type_view[attacker_id];
    if (skill_type != static_cast<int>(SkillType::Physical)
        && skill_type != static_cast<int>(SkillType::Special)) {
        return;   // 属性技能不触发（"物理攻击或者特殊攻击"/"受到普通攻击"）
    }
    const bool is_physical = (skill_type == static_cast<int>(SkillType::Physical));
    const int defender_id = 1 - attacker_id;

    // 天女式复制来的"毒"：走**现代**通道（游戏实测：复制的毒施加走现代异常效果，
    // 会被现代弹控/抗性响应，已不是主动毒——用户 2026-09-16 口径）。
    // 覆写概率（99%）与"取消物/特区分"由 EffectiveTrait 的覆写字段表达，与本钩同读。
    for (const TraitOverlay& overlay : ctx->trait_state_[attacker_id].copies) {
        const EffectiveTrait& t = overlay.trait;
        if (!t.modern_anomaly_channel) {
            continue;
        }
        const bool is_poison = (t.kind == TraitKind::ActivePoisonPhysical
                                || t.kind == TraitKind::ActivePoisonSpecial
                                || t.kind == TraitKind::PassivePoison);
        if (!is_poison) {
            continue;
        }
        // 生命周期判活（与 effective_common_trait 同款：来源方登场槽 + epoch）——
        // ⚠️ 天女式复制（来源是对方**全队**、每回合重刷）用 source_slot=-1 / valid_id=0，
        //    这两个判据对它是无操作，正确性由"每回合重建"保证（见 soul_lib 的刷新节点）。
        if (overlay.source_valid_id != 0
            && overlay.source_valid_id != ctx->round_effect_valid_id[overlay.source_owner]) {
            continue;
        }
        if (overlay.source_slot >= 0 && overlay.source_owner >= 0
            && ctx->on_stage[overlay.source_owner] != overlay.source_slot) {
            continue;
        }
        if (t.kind != TraitKind::PassivePoison) {
            // 主动毒：按类别门控（any_attack_type=true 时不区分物/特，仍限攻击技能）
            if (!t.any_attack_type
                && t.kind != (is_physical ? TraitKind::ActivePoisonPhysical
                                          : TraitKind::ActivePoisonSpecial)) {
                continue;
            }
        } else {
            continue;   // 被动毒（受物攻弹给攻方）由守方槽处理，不在这里
        }
        if (!is_valid_abnormal_status_id(t.args[1])) {
            continue;
        }
        // 概率闸门（亮节族，2026-09-22）：按**实际概率**先过闸门改写，再走原有掷点。
        // ⚠️ 掷点**刻意留在原处**（不搬进原语的 chance_pct）：本文件与 trait_state.h 都记录了
        //    "无条件掷点会移位全局 rand 序列、连带伤害浮动/闪避判定整体错位"的历史事故
        //    （2026-09-16 四个场景因此回归）。搬进原语会让 [duration rand] 与 [概率 rand]
        //    互换次序，那是**整场随机序列**的改动，与"给闸门加覆盖"这件事无关。
        //    两条路径共用同一道 rewrite_anomaly_chance，语义不分叉。
        // 实际概率取 trait_proc_permille（已含天女式 proc_override 覆写）；proc_forced
        // （"取消触发条件"）视同 100%——与 trait_proc_roll 的短路口径一致（都不消耗 rand）。
        const int declared_pct = t.proc_forced ? 100 : trait_proc_permille(t) / 10;
        const int gated_pct = ctx->rewrite_anomaly_chance(defender_id, attacker_id, declared_pct,
                                                          ChanceSource::Trait);
        if (!ctx->roll_legacy_gate(
                gated_pct, 100,
                trait_chance(t.kind, TraitChanceSubsite::CopiedPoisonProc, attacker_id, defender_id),
                ChanceSingleton::SkipDraw)) {
            continue;
        }
        if (ctx->getPet(defender_id).hp() <= 0) {
            continue;
        }
        const int duration = ctx->choose_legacy_range(
            2, 3, trait_chance(t.kind, TraitChanceSubsite::CopiedPoisonDuration, attacker_id, defender_id),
            ChanceSingleton::ConsumeDraw);
        (void)apply_anomaly(ctx, defender_id, t.args[1], duration, attacker_id);   // **现代**通道
    }

    // ── 主动毒：攻方本体槽，物/特类别匹配后令**守方**中招（主动毒通道）──
    // ⚠️ 回合数掷点只在**确实要施加**时才消耗（duration 的计算放在分支内）——
    //    本仓库的伤害/命中断言依赖既有 rand 序列（场景 013/031/053/054 都因此抓过），
    //    无条件掷点会给所有场景移位。
    const EffectiveTrait& atk_own = ctx->trait_state_[attacker_id].own;
    const TraitKind active_want = is_physical ? TraitKind::ActivePoisonPhysical
                                              : TraitKind::ActivePoisonSpecial;
    if (atk_own.kind == active_want && !ctx->is_trait_suppressed(attacker_id, atk_own.kind)
        && is_valid_abnormal_status_id(atk_own.args[1])) {
        // 概率闸门（亮节族）：同上——裁定后再掷点，掷点位置不动（rand 序列不变）。
        const int declared_pct = atk_own.proc_forced ? 100 : trait_proc_permille(atk_own) / 10;
        const int gated_pct = ctx->rewrite_anomaly_chance(defender_id, attacker_id, declared_pct,
                                                          ChanceSource::Trait);
        if (ctx->roll_legacy_gate(
                gated_pct, 100,
                trait_chance(atk_own.kind, TraitChanceSubsite::Proc, attacker_id, defender_id),
                ChanceSingleton::SkipDraw)) {
            const ElfPet& defender = ctx->seerRobot[defender_id].elfPets[ctx->on_stage[defender_id]];
            if (defender.hp() > 0) {
                const int duration = ctx->choose_legacy_range(
                    2, 3, trait_chance(atk_own.kind, TraitChanceSubsite::PoisonDuration, attacker_id, defender_id),
                    ChanceSingleton::ConsumeDraw);
                (void)apply_anomaly_ancient(ctx, defender_id, atk_own.args[1], duration,
                                            attacker_id);
            }
        }
    }

    // ── 被动毒：守方本体槽，"受到普通攻击（=物攻，用户 2026-09-16 确认）"时令**攻方**中招。
    //    遗留裸施加：apply_anomaly_raw 什么都不检测（免疫/弹控/抗性/转化全穿）。
    if (is_physical) {
        const EffectiveTrait& def_own = ctx->trait_state_[defender_id].own;
        if (def_own.kind == TraitKind::PassivePoison
            && !ctx->is_trait_suppressed(defender_id, def_own.kind)
            && is_valid_abnormal_status_id(def_own.args[1])) {
            // 概率闸门（亮节族）：同上——裁定后再掷点，掷点位置不动（rand 序列不变）。
            // ⚠️ 官方"亮节"原文点名覆盖**被动毒**（"直接针对控场宝石、主动毒、被动毒"），
            //    所以这一档虽然走 Raw 通道（什么都不检测），闸门照样要问。
            const int declared_pct = def_own.proc_forced ? 100
                                                         : trait_proc_permille(def_own) / 10;
            const int gated_pct = ctx->rewrite_anomaly_chance(attacker_id, defender_id,
                                                              declared_pct, ChanceSource::Trait);
            if (ctx->roll_legacy_gate(
                    gated_pct, 100,
                    trait_chance(def_own.kind, TraitChanceSubsite::Proc, defender_id, attacker_id),
                    ChanceSingleton::SkipDraw)) {
                const ElfPet& attacker = ctx->seerRobot[attacker_id].elfPets[ctx->on_stage[attacker_id]];
                if (attacker.hp() > 0) {
                    const int duration = ctx->choose_legacy_range(
                        2, 3, trait_chance(def_own.kind, TraitChanceSubsite::PoisonDuration, defender_id, attacker_id),
                        ChanceSingleton::ConsumeDraw);
                    (void)apply_anomaly_raw(ctx, attacker_id, def_own.args[1], duration,
                                            defender_id);
                }
            }
        }
    }
}
