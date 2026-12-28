// 1147（战·盖世破元 38539 等）：「未击败对手则消除对手能力提升状态」。
// 和 1963 同义：命中时武装，在本次行动后判断原目标是否仍在场且存活，
// 不以是否造成正伤害代替未击败。载体示例：https://news.4399.com/gonglue/seer/tujian/778724.htm

#include "common.h"

namespace {

constexpr int kSurvivorClear = 1147;

EffectResult gaia_survivor_clear(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx && args.int_args && (args.int_count == 2 || args.int_count == 8),
                     kSurvivorClear, args, "需要 [己, 对手, 双方槽?, 用技序号?, 回合?, 双方登场世代?]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    EFFECT_ARG_GUARD(owner >= 0 && owner < 2 && target == 1 - owner,
                     kSurvivorClear, args, "需要合法双方");
    if (args.int_count == 2) {
        const State phase = acting_side_is_first(ctx) ? State::BATTLE_FIRST_AFTER_ACTION
                                                      : State::BATTLE_SECOND_AFTER_ACTION;
        const int round = ctx->roundCount;
        Effect effect(kSurvivorClear, 0, owner, 0,
                      EffectArgs({owner, target, ctx->on_stage[owner], ctx->on_stage[target],
                                  ctx->skill_use_seq[owner], round, ctx->watcher_valid_id[owner],
                                  ctx->watcher_valid_id[target]}), &gaia_survivor_clear);
        ContinuousEffect settle(std::move(effect), phase, owner, 1, round);
        settle.source_id_ = kSurvivorClear;
        settle.scope_ = EffectScope::TEAM;  // 当次行动桥不因断回合失效；下场由登场世代防串。
        settle.once_ = true;
        ctx->register_skill_effect(phase, owner, std::move(settle));
        return EffectResult::kOk;
    }

    const int foe_slot = args.int_args[3];
    if (ctx->on_stage[owner] == args.int_args[2] && ctx->on_stage[target] == foe_slot &&
        ctx->skill_use_seq[owner] == args.int_args[4] && ctx->roundCount == args.int_args[5] &&
        ctx->watcher_valid_id[owner] == args.int_args[6] && ctx->watcher_valid_id[target] == args.int_args[7] &&
        ctx->getPet(target).hp() > 0 &&
        !ctx->is_death_registered(target, foe_slot)) {
        (void)g_core->clear_stat_boosts_as(ctx, target, owner);
    }
    return EffectResult::kOk;
}

}  // namespace

SKILL_EFFECT_AUDITED(kSurvivorClear, gaia_survivor_clear)
