// 2388（寻时片像 29500、荒予咒缚 29246）：「消耗自身当前体力」，伤害点数另取最大体力。
// DB 两载体均无“解除成功”条件；命中即解除、支付，在同次伤害阶段结算指定系别。
// 属性伤害在技能效果后结算：https://www.bilibili.com/opus/1228100161218019337

#include <cstdint>

#include "common.h"

namespace {

constexpr int kAttributeCost = 2388;

int hp_percent(int hp, int pct) {
    return static_cast<int>(static_cast<std::int64_t>(hp) * pct / 100);
}

EffectResult senises_attribute_cost(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx && args.int_args && (args.int_count == 5 || args.int_count == 10),
                     kAttributeCost, args, "需要技能行参或同次属性伤害载荷");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    EFFECT_ARG_GUARD(owner >= 0 && owner < 2 && target == 1 - owner,
                     kAttributeCost, args, "需要合法双方");

    if (args.int_count == 5) {
        const int cost_pct = args.int_args[2];
        const int damage_pct = args.int_args[3];
        const int elem = args.int_args[4];
        // 两个载体均自耗 35%，不是致死的自爆结算。
        EFFECT_ARG_GUARD(cost_pct >= 0 && cost_pct < 100 && damage_pct > 0 && damage_pct <= 100 && elem > 0,
                         kAttributeCost, args, "需要非致死自耗、最大体力百分比和系别");
        (void)g_core->dispel_active_anomalies(ctx, owner);
        auto& self = ctx->getPet(owner);
        self.hp() -= hp_percent(self.hp(), cost_pct);  // 体力消耗，不是伤害，不经过自己的盾罩。
        const int points = hp_percent(max_hp_of(ctx, owner), damage_pct);
        if (points <= 0) return EffectResult::kOk;

        const State phase = acting_side_is_first(ctx) ? State::BATTLE_FIRST_ATTACK_DAMAGE
                                                      : State::BATTLE_SECOND_ATTACK_DAMAGE;
        const int round = ctx->roundCount;
        Effect effect(kAttributeCost, 0, owner, 0,
                      EffectArgs({owner, target, ctx->on_stage[owner], ctx->on_stage[target],
                                  ctx->skill_use_seq[owner], round, ctx->watcher_valid_id[owner],
                                  ctx->watcher_valid_id[target], points, elem}), &senises_attribute_cost);
        ContinuousEffect hit(std::move(effect), phase, owner, 1, round);
        hit.source_id_ = kAttributeCost;
        hit.scope_ = EffectScope::TEAM;  // 只跨到同次伤害时点；用登场世代而非回合票判定是否换人。
        hit.once_ = true;
        ctx->register_skill_effect(phase, owner, std::move(hit));
        return EffectResult::kOk;
    }

    if (ctx->on_stage[owner] == args.int_args[2] && ctx->on_stage[target] == args.int_args[3] &&
        ctx->skill_use_seq[owner] == args.int_args[4] && ctx->roundCount == args.int_args[5] &&
        ctx->watcher_valid_id[owner] == args.int_args[6] && ctx->watcher_valid_id[target] == args.int_args[7] &&
        ctx->getPet(owner).hp() > 0) {
        const int element[2] = {args.int_args[9], 0};
        (void)g_core->deal_attribute_damage(ctx, target, args.int_args[8], element, owner);
    }
    return EffectResult::kOk;
}

}  // namespace

SKILL_EFFECT_AUDITED(kAttributeCost, senises_attribute_cost)
