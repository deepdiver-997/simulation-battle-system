// 841: 双方同时降低 1/{0} 最大体力。Each active pet contributes its own
// pre-effect cap; preserve the fraction by rounding the remainder up, not
// the subtraction. Use the nonlethal cap primitive, not a damage channel.
// Local reference 346b50de; same-effect carrier:
// https://news.4399.com/gonglue/seer/tujian/938591.htm
#include "common.h"

namespace {
constexpr int kMutualHpCap = 841;

EffectResult midiou_mutual_hp_cap(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx && g_core && g_core->reduce_max_hp_flat && args.int_args && args.int_count == 3,
                     kMutualHpCap, args, "expected owner, opponent and divisor");
    const int owner = args.int_args[0], foe = args.int_args[1], divisor = args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner < 2 && foe == 1-owner && divisor > 0,
                     kMutualHpCap, args, "expected opposing sides and a positive divisor");

    const int own_cut = max_hp_of(ctx, owner)/divisor;
    const int foe_cut = max_hp_of(ctx, foe)/divisor;
    if (own_cut > 0) (void)g_core->reduce_max_hp_flat(ctx, owner, ctx->on_stage[owner], own_cut, /*floor=*/1);
    if (foe_cut > 0) (void)g_core->reduce_max_hp_flat(ctx, foe, ctx->on_stage[foe], foe_cut, /*floor=*/1);
    return EffectResult::kOk;
}
}  // namespace

SKILL_EFFECT_AUDITED(kMutualHpCap, midiou_mutual_hp_cap)
