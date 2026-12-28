// 1693（战·神罡不灭 29045 等）："每回合使用技能附加…百分比伤害"。
// 窗口沿用同模板 1213：武装当回合不结算，随后 N 回合只在自己的用技后处理。
// 《赛学选修6》把 1693 列作逐段观测：体力和护罩均无变化才补真伤；
// 护罩吸收、转护罩、转体力所造成的变化都不是免疫。https://www.bilibili.com/opus/935724561825005572

#include "common.h"

namespace {

constexpr int kGaiaPercentWindow = 1693;

EffectResult gaia_percent_window(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx && args.int_args && (args.int_count == 5 || args.int_count == 6),
                     kGaiaPercentWindow, args, "需要 [己, 对手, 回合, 分母, 真伤, 武装回合?]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int rounds = args.int_args[2];
    const int denominator = args.int_args[3];
    const int true_damage = args.int_args[4];
    EFFECT_ARG_GUARD(owner >= 0 && owner < 2 && target == 1 - owner && rounds > 0 &&
                         denominator > 0 && true_damage >= 0,
                     kGaiaPercentWindow, args, "需要合法双方、正窗口/分母、非负真伤");

    if (args.int_count == 5) {
        // 窗口条目只持整数，并与技能节点共用同一审计注册入口。
        const std::vector<int> payload{owner, target, rounds, denominator, true_damage, ctx->roundCount};
        for (const State state : {State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION}) {
            register_next_rounds_effect(ctx, state, owner, kGaiaPercentWindow, rounds, payload,
                                        &gaia_percent_window);
        }
        return EffectResult::kOk;
    }

    const int first = ctx->preemptive_right == PreemptiveRight::SEER_ROBOT_2 ? 1 : 0;
    const bool own_action = (ctx->currentState == State::BATTLE_FIRST_AFTER_ACTION && first == owner)
                         || (ctx->currentState == State::BATTLE_SECOND_AFTER_ACTION && first != owner);
    if (!own_action || ctx->roundCount <= args.int_args[5] || !executed_skill_this_round(ctx, owner)) {
        return EffectResult::kOk;
    }

    // 出伤前被封禁，不是对手抵消了已发出的百分比段。
    if (ctx->rule_center_.is_attack_nullified(owner, ctx->roundCount) ||
        g_core->get_abnormal_status_end_round(ctx, owner, static_cast<int>(AbnormalStatusId::Submission)) >
            ctx->roundCount) {
        return EffectResult::kOk;
    }
    const ElfPet& defender = ctx->getPet(target);
    const int hp_before = defender.hp();
    const int amount = max_hp_of(ctx, target) / denominator;
    if (hp_before <= 0 || amount <= 0) {
        return EffectResult::kOk;
    }
    const int hood_before = defender.hood_bank_.total();
    (void)g_core->deal_pink_damage(ctx, target, amount, DamageKind::PERCENT_VALUE, owner);
    if (true_damage > 0 && defender.hp() == hp_before && defender.hood_bank_.total() == hood_before) {
        (void)g_core->deal_true_damage(ctx, target, true_damage, owner);
    }
    return EffectResult::kOk;
}

}  // namespace

SKILL_EFFECT_AUDITED(kGaiaPercentWindow, gaia_percent_window)
