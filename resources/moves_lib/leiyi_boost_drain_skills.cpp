// 2164（雷·极光千刃 37906 等）：「每有1级能力提升吸取…」；任一方异常时翻倍。
// 载体图鉴：https://news.4399.com/gonglue/seer/tujian/1004296.htm
// 沿用固定吸取的双段口径：固定伤害与同额恢复各走自己的管线。护罩只处理伤害段；
// 臣服等在发出伤害前就拦住吸取的条件，不生成独立恢复段。

#include "common.h"

#include <numerical-calculation/calculation.h>

namespace {

constexpr int kBoostDrain = 2164;

bool sees_anomaly(BattleContext* ctx, int side) {
    for (int status = 0; status < kOfficialAbnormalStatusSlotCount; ++status) {
        if (g_core->has_active_anomaly(ctx, side, status)) {
            return true;
        }
    }
    return false;
}

EffectResult leiyi_boost_drain(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx && args.int_args && args.int_count == 3, kBoostDrain, args,
                     "需要 [己, 对手, 每级吸取量]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int points = args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner < 2 && target == 1 - owner && points >= 0,
                     kBoostDrain, args, "需要合法双方和非负吸取量");
    if (points == 0 || ctx->getPet(owner).hp() <= 0 || ctx->getPet(target).hp() <= 0 ||
        ctx->rule_center_.is_attack_nullified(owner, ctx->roundCount) ||
        g_core->get_abnormal_status_end_round(ctx, owner, static_cast<int>(AbnormalStatusId::Submission)) >
            ctx->roundCount) {
        return EffectResult::kOk;
    }

    int levels = 0;
    for (const int level : ctx->ws.view_levels[owner]) {
        levels += std::max(0, level);
    }
    if (levels == 0) {
        return EffectResult::kOk;
    }
    if (sees_anomaly(ctx, owner) || sees_anomaly(ctx, target)) {
        levels *= 2;
    }
    const int amount = checked_pct_mul(points, (levels - 1) * 100, "2164 boost drain");
    (void)g_core->deal_pink_damage(ctx, target, amount, DamageKind::FIXED, owner);
    (void)g_core->heal_amount(ctx, owner, amount);
    return EffectResult::kOk;
}

}  // namespace

SKILL_EFFECT_AUDITED(kBoostDrain, leiyi_boost_drain)
