// 星光·鲁斯王（4648）魂印 2236：星海之浸与一次性保命，必暴待补。
// 证据：effect_icon 1848 / effect_des 269，https://github.com/SeerAPI/seer-unity-assets
// 保命的即时结算与窗口：https://www.bilibili.com/opus/945511435053563992
// 等级由当前战斗工厂固定为 100。
#include "starlight_marks.h"

namespace {

constexpr auto kMark = starlight::Mark::Sea;
constexpr int kMarkId = starlight::mark_id(kMark);
constexpr int kLethalUsed = kMarkId * 100 + 1;
constexpr State kFirstState = State::BATTLE_ROUND_START;
constexpr State kLastState = State::BATTLE_ROUND_REDUCTION_NEW_ROUND_END;

// Inclusive battle window, not the later death/defeat adjudication states.
static_assert(State::OPERATION_ENTER_STAGE < kFirstState && kFirstState < kLastState &&
              kLastState < State::BATTLE_OLD_ROUND_END_2);

void on_lethal_damage(BattleContext* ctx, const LethalDamageNotice& notice) {
    if (!g_core || notice.state < kFirstState || notice.state > kLastState) {
        return;
    }
    ElfPet* host = starlight::exact_host(*ctx, notice.side, notice.slot, kMark);
    if (!host || host->hp() != 0 || !host->soulmark_storage.emplace(kLethalUsed, true).second) {
        return;
    }

    // Consume before acting. The synchronous positive-to-zero hook is before defeat;
    // leaving 1 HP is intrinsic survival, not healing. Only the refill can be blocked/modified.
    host->hp() = 1;
    const int foe = ctx->opponent(notice.side);
    g_core->clear_stat_boosts_as(ctx, foe, notice.side);
    g_core->break_round_effects(ctx, foe);
    g_core->heal_amount(ctx, notice.side, resolve_pet_max_hp(*host));
    for (int i = 0; i < static_cast<int>(host->skills.size()); ++i) {
        g_core->pp_restore_slot(ctx, notice.side, notice.slot, i);
    }

    const int current_hp = host->hp();
    host->shield_bank_.add(ShieldBank::kSoulShieldPriority, current_hp, kMarkId, /*duration=*/0);
    host->hood_bank_.add(ShieldBank::kSoulShieldPriority, current_hp, kMarkId, /*duration=*/0);
}

EffectResult on_enter(BattleContext* ctx, const EffectArgs& args) {
    if (!ctx || !args.int_args || args.int_count < 3) {
        return EffectResult::kOk;
    }
    const int owner = args.int_args[0];
    const int slot = resolve_subject_slot_from_args(args);
    const ElfPet* host = starlight::exact_host(*ctx, owner, slot, kMark);
    if (host && host->hp() > 0 && !host->soulmark_storage.count(kLethalUsed)) {
        ctx->register_lethal_damage_hook(owner, slot, kMarkId, &on_lethal_damage);
    }
    return starlight::on_enter<kMark>(ctx, args);
}

}  // namespace

SOUL_PROGRAM(kMarkId,
             {SoulMarkNodeRef(State::OPERATION_ENTER_EXIT_STAGE, &on_enter,
                              /*once=*/false, /*early=*/true, SoulScope::STAGE),
              SoulMarkNodeRef(State::BATTLE_FIRST_AFTER_ACTION, &starlight::after_attack_use<kMark>),
              SoulMarkNodeRef(State::BATTLE_SECOND_AFTER_ACTION, &starlight::after_attack_use<kMark>)});
