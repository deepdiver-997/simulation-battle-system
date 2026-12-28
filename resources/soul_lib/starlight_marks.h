#ifndef SOUL_LIB_STARLIGHT_MARKS_H
#define SOUL_LIB_STARLIGHT_MARKS_H

#include <algorithm>
#include <array>

#include "common.h"
#include "../starlight_mark_state.h"

namespace starlight {

constexpr int rule_key(Mark mark) { return mark_id(mark) * 100 + 3; }
constexpr int watcher_key(Mark mark) { return mark_id(mark) * 100 + 4; }
constexpr int kFloraReader = mark_id(Mark::Flora) * 100 + 5;
constexpr int kDamageDeliveryGroup = mark_id(Mark::Flora);  // Shared by the three mark watchers.

constexpr int host_id(Mark mark) {
    switch (mark) {
        case Mark::Flora: return 4647;
        case Mark::Sea: return 4648;
        case Mark::Fire: return 4649;
    }
    return -1;
}

constexpr int consuming_element(Mark mark) {
    switch (mark) {
        case Mark::Flora: return 3;  // Fire
        case Mark::Sea: return 1;    // Grass
        case Mark::Fire: return 2;   // Water
    }
    return -1;
}

inline bool same_stage(const BattleContext& ctx, int side, int slot, int epoch) {
    return ctx.on_stage[side] == slot && ctx.watcher_valid_id[side] == epoch;
}

inline void consume(BattleContext& ctx, int bearer, Mark mark) {
    auto& pet = ctx.getPet(bearer);
    const int rule = stage_int(pet, rule_key(mark));
    const int watcher = stage_int(pet, watcher_key(mark));
    pet.on_stage_storage.erase(expiry_key(mark));
    pet.on_stage_storage.erase(rule_key(mark));
    pet.on_stage_storage.erase(watcher_key(mark));
    if (rule > 0) ctx.rule_center_.revoke(rule);
    if (watcher > 0) ctx.event_center_.remove_watcher(watcher);
}

inline void after_damage(BattleContext* ctx, const BattleEvent& ev, int bearer, int slot, int epoch) {
    if (!g_core || ev.target != bearer || ev.actor != 1 - bearer || ev.amount <= 0
        || ev.damage_kind != static_cast<int>(DamageKind::NORMAL)
        || (ev.state != static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE)
            && ev.state != static_cast<int>(State::BATTLE_SECOND_ATTACK_DAMAGE))
        || ev.target_stage != EventStageIdentity{slot, epoch}
        || ev.actor_stage.slot < 0
        || !same_stage(*ctx, ev.actor, ev.actor_stage.slot, ev.actor_stage.epoch)
        || !same_stage(*ctx, bearer, slot, epoch) || ctx->getPet(bearer).hp() <= 0) {
        return;
    }

    // Freeze the eligible marks for this hit. It is the attacking pet's element, not the
    // skill's element or the original caster, that qualifies a mark for consumption.
    const auto& elements = ctx->getPet(ev.actor).elementalAttributes;
    struct Followup { Mark mark; int watcher; bool matches; };
    std::array<Followup, 3> followups{};
    auto end = followups.begin();
    for (const Mark mark : {Mark::Flora, Mark::Sea, Mark::Fire}) {
        if (!has_mark(*ctx, bearer, mark)) continue;
        const int watcher = stage_int(ctx->getPet(bearer), watcher_key(mark));
        if (watcher <= 0) continue;
        const int match = consuming_element(mark);
        *end++ = {mark, watcher, elements[0] == match || elements[1] == match};
    }
    std::sort(followups.begin(), end, [](const Followup& a, const Followup& b) {
        return a.watcher < b.watcher;
    });

    const int half = ev.amount / 2;
    for (auto it = followups.begin(); it != end && half > 0; ++it) {
        if (!same_stage(*ctx, bearer, slot, epoch)) return;
        if (ctx->getPet(bearer).hp() <= 0) break;
        g_core->deal_pink_damage(ctx, bearer, half, DamageKind::PERCENT_VALUE, ev.actor);
    }
    if (!same_stage(*ctx, bearer, slot, epoch)) return;
    const bool fell_to_pink = ctx->getPet(bearer).hp() <= 0;
    for (auto it = followups.begin(); it != end; ++it) {
        if (!same_stage(*ctx, bearer, slot, epoch)) return;
        // A synchronous callback can reapply a mark while damage is resolving. Its new
        // watcher, not its possibly reused rule handle, identifies the new application.
        if (!it->matches || stage_int(ctx->getPet(bearer), watcher_key(it->mark)) != it->watcher) continue;
        consume(*ctx, bearer, it->mark);
        if (ctx->getPet(bearer).hp() > 0) {
            g_core->deal_true_damage(ctx, bearer, ev.amount, ev.actor);
        } else if (fell_to_pink) {
            // Do not enter the normal zero-HP primitive: this packet must not signal a
            // second exhaustion or overwrite the powder hit's actual damage/kill credit.
            BattleEvent packet{EventType::EVENT_DAMAGE_PACKET, ev.actor, bearer, 0, ev.state};
            packet.damage_kind = static_cast<int>(DamageKind::TRUE_DMG);
            packet.target_stage = ev.target_stage;
            packet.nominal_amount = ev.amount;
            ctx->event_center_.emit(packet);
        }
    }
}

inline void arm_flora_reader(BattleContext& ctx, int bearer) {
    // This sentinel survives consumption, but not a switch. The reader checks the live
    // mark each time; refresh and consume/reapply must not install another multiplier.
    if (!ctx.getPet(bearer).on_stage_storage.emplace(kFloraReader, true).second) return;
    ctx.register_damage_effect(DamagePhase::REDUCE_PCT, bearer, DamageEffectCategory::MITIGATE,
        [](BattleContext* c, int owner) {
            auto& damage = c->resolvedDamage;
            if (damage.isRed && damage.attackerId == owner && damage.final > 0 && has_mark(*c, owner, Mark::Flora)) {
                damage.final /= 2;
            }
        });
}

inline void apply(BattleContext& ctx, int bearer, int rounds, Mark mark) {
    const int slot = ctx.on_stage[bearer];
    if (rounds <= 0 || slot < 0 || ctx.getPet(bearer).hp() <= 0) return;
    auto& pet = ctx.getPet(bearer);
    const int expires = ctx.roundCount + rounds;
    if (stage_int(pet, expiry_key(mark)) == expires) return;
    if (const int old = stage_int(pet, watcher_key(mark)); old > 0) ctx.event_center_.remove_watcher(old);

    int rule = 0;
    switch (mark) {
        case Mark::Flora:
            arm_flora_reader(ctx, bearer);
            break;
        case Mark::Sea:
            rule = ctx.rule_center_.grant_skill_ban(bearer, mark_id(mark), bearer, rounds,
                                                    ctx.roundCount, EffectScope::ON_STAGE);
            break;
        case Mark::Fire:
            rule = ctx.rule_center_.grant_heal_block_all(bearer, slot, mark_id(mark), rounds, ctx.roundCount);
            break;
    }
    // roundCount is zero-based; a before-battle window of three covers rounds 1–3.
    const int epoch = ctx.watcher_valid_id[bearer];
    const int watcher = ctx.event_center_.register_watcher(
        EventType::EVENT_TAKE_DAMAGE, bearer, ctx.roundCount, rounds, false,
        [bearer, slot, epoch](BattleContext* c, const BattleEvent& ev) {
            after_damage(c, ev, bearer, slot, epoch);
        }, WatcherScope::ON_STAGE, epoch, mark_id(mark),
        BattleCallbackCopy::Unverified, kDamageDeliveryGroup);
    pet.on_stage_storage.insert_or_assign(expiry_key(mark), expires);
    pet.on_stage_storage.insert_or_assign(rule_key(mark), rule);
    pet.on_stage_storage.insert_or_assign(watcher_key(mark), watcher);
}

inline ElfPet* exact_host(BattleContext& ctx, int side, int slot, Mark mark) {
    if (side < 0 || side > 1 || slot < 0 || ctx.on_stage[side] != slot) return nullptr;
    auto& roster = ctx.seerRobot[side].elfPets;
    if (slot >= static_cast<int>(roster.size())) return nullptr;
    auto& pet = roster[slot];
    return pet.id == host_id(mark) && pet.soulMark.id == mark_id(mark) && pet.soulMark.monster_id == host_id(mark)
               ? &pet : nullptr;
}

template<Mark mark>
inline EffectResult on_enter(BattleContext* ctx, const EffectArgs& args) {
    if (!ctx || !args.int_args || args.int_count < 3) return EffectResult::kOk;
    const int owner = args.int_args[0];
    const auto* host = exact_host(*ctx, owner, resolve_subject_slot_from_args(args), mark);
    if (!host || host->hp() <= 0) return EffectResult::kOk;
    // The common binder takes the first two integers for participant indices; they are
    // the durations in these three rows, so read them from the exact host's raw data.
    const auto& raw = host->soulMark.args.owned_int_args;
    const int foe = ctx->opponent(owner);
    if (raw.size() >= 2 && g_core && g_core->restraint_multiplier && ctx->on_stage[foe] >= 0
        && g_core->restraint_multiplier(host->elementalAttributes.data(),
                                        ctx->getPet(foe).elementalAttributes.data()) > 1.0) {
        apply(*ctx, foe, raw[0], mark);
    }
    return EffectResult::kOk;
}

template<Mark mark>
inline EffectResult after_attack_use(BattleContext* ctx, const EffectArgs& args) {
    if (!ctx || !args.int_args || args.int_count < 3) return EffectResult::kOk;
    const int owner = args.int_args[0];
    const auto* host = exact_host(*ctx, owner, resolve_subject_slot_from_args(args), mark);
    if (!host || !ctx->ws.skill_resolution_ready[owner]) return EffectResult::kOk;
    const auto& raw = host->soulMark.args.owned_int_args;
    const auto type = static_cast<SkillType>(ctx->ws.skill_type_view[owner]);
    if (raw.size() >= 2 && (type == SkillType::Physical || type == SkillType::Special)) {
        apply(*ctx, ctx->opponent(owner), raw[1], mark);
    }
    return EffectResult::kOk;
}

}  // namespace starlight

#endif
