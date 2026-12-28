// 529「使自身体力百分比与对手体力百分比对调」：交换是重置，不走治疗或伤害。
// 证据：effect_info 529（零参数）、moves 32339/22678 等，https://github.com/SeerAPI/seer-unity-assets
#include "common.h"

namespace {

EffectResult swap_hp_ratios_529(BattleContext* ctx, const EffectArgs& args) {
    if (!ctx || !g_core || !g_core->swap_hp_ratios || !args.int_args || args.int_count < 2) {
        return EffectResult::kOk;
    }
    const int owner = args.int_args[0];
    if (owner < 0 || owner > 1 || args.int_args[1] != ctx->opponent(owner)) return EffectResult::kOk;

    const auto& ws = ctx->ws;
    if (ws.skill_resolution_ready[owner] && ws.skill_exec_result[owner] == SkillExecResult::HIT &&
        !ws.hit_invalid_detected[owner]) {
        g_core->swap_hp_ratios(ctx);
    }
    return EffectResult::kOk;
}

}  // namespace

SKILL_EFFECT_AUDITED(529, swap_hp_ratios_529);
