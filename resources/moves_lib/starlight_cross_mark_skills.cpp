// 星光三宠联动 2178–2180：命中持对应印记的对手时，走普通攻击增伤加算区。
// 证据：effect_info 2178–2180 / moves 37380–37382、37391，https://github.com/SeerAPI/seer-unity-assets
#include "common.h"
#include "../starlight_mark_state.h"

#include <limits>

namespace {

template<starlight::Mark mark>
EffectResult cross_mark_amp(BattleContext* ctx, const EffectArgs& args) {
    if (!ctx || !args.int_args || args.int_count < 3) return EffectResult::kOk;
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int pct = args.int_args[2];
    if (owner < 0 || owner > 1 || target != ctx->opponent(owner) || pct <= 0
        || ctx->on_stage[owner] < 0 || !starlight::has_mark(*ctx, target, mark)) {
        return EffectResult::kOk;
    }
    const auto& ws = ctx->ws;
    const auto& flags = ws.skill_resolution_flags[owner];
    if (!ws.skill_resolution_ready[owner] || ws.skill_exec_result[owner] != SkillExecResult::HIT
        || !flags.registerSkillEffects || !flags.allowAttackDamagePipeline || ws.hit_invalid_detected[owner]
        || !executed_skill_is_attack(ctx, owner)) {
        return EffectResult::kOk;
    }

    const int own_hp = ctx->getPet(owner).hp();
    const int enemy_hp = ctx->getPet(target).hp();
    if (own_hp <= 0 || enemy_hp <= 0) return EffectResult::kOk;
    // Do not rewrite power: the ordinary AMP slot is consumed after any multi-hit recalculation.
    if (own_hp >= enemy_hp) return effect_set_damage_amp(ctx, args);
    if (pct > std::numeric_limits<int>::max() / 2) return EffectResult::kOk;
    return effect_set_damage_amp(ctx, EffectArgs({owner, target, pct * 2}));
}

EffectResult effect_2178_flora_amp(BattleContext* ctx, const EffectArgs& args) {
    return cross_mark_amp<starlight::Mark::Flora>(ctx, args);
}

EffectResult effect_2179_fire_amp(BattleContext* ctx, const EffectArgs& args) {
    return cross_mark_amp<starlight::Mark::Fire>(ctx, args);
}

EffectResult effect_2180_sea_amp(BattleContext* ctx, const EffectArgs& args) {
    return cross_mark_amp<starlight::Mark::Sea>(ctx, args);
}

}  // namespace

SKILL_EFFECT_AUDITED(2178, effect_2178_flora_amp);
SKILL_EFFECT_AUDITED(2179, effect_2179_fire_amp);
SKILL_EFFECT_AUDITED(2180, effect_2180_sea_amp);
