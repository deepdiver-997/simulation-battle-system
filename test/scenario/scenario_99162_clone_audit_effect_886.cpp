// Effect 886: full DB carrier 28530 [886:30], with its native HIT cast.
// Clone the armed next-attack promise, then exercise its real ROUND_START,
// first/second AFTER_ACTION, and active EVENT_SWAP paths without changing emitters.
#include "clone_audit_stored_checkpoint.h"

#include <effects/spirit_lifecycle.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kReserve = 1;
constexpr int kEffect = 886, kPct = 30, kPending = 886000, kArmed = 886900;
constexpr int kCarrier = 28530, kAim = 20065, kPhysical = 10037, kSpecial = 10295, kQuick = 11043;
constexpr int kCast = 0, kStatus = 1, kRed = 2, kBlue = 3;
constexpr unsigned kSeed = 1234u;
constexpr std::uint64_t kNodeKey = (std::uint64_t{kEffect} << 32) | kEffect;
constexpr std::array kTimings{State::BATTLE_ROUND_START, State::BATTLE_FIRST_AFTER_ACTION,
                              State::BATTLE_SECOND_AFTER_ACTION};

std::array<SeerRobot, 2> fixture() {
    const std::array<int, 5> own{kCarrier, kAim, kPhysical, kSpecial, kPhysical};
    const std::array<int, 5> opp{kQuick, kPhysical, kPhysical, kPhysical, kPhysical};
    const auto owner = scenario::make_pet(1, "audit caster", own, 220, 220, 5000);
    const auto reserve = scenario::make_pet(2, "audit caster reserve", own, 220, 220, 5000);
    const auto foe = scenario::make_pet(3, "audit target", opp, 100, 85, 5000);
    const auto foe_reserve = scenario::make_pet(4, "audit target reserve", opp, 100, 85, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, foe_reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void pending(const BattleContext& ctx, int value) {
    CHECK(ctx.plugin_storage.size() == 2 && battle_int_slot(ctx, kArmed) == 1 &&
              battle_int_slot(ctx, kPending) == value,
          "886 retained the actual two typed int slots with pending=" << value);
}

void nodes(const BattleContext& ctx, int cast_round, EffectFn fn) {
    for (const auto timing : kTimings) {
        const auto& bucket = ctx.skills_effects.at(timing, kOwner);
        const auto it = bucket.find(kNodeKey);
        CHECK(it != bucket.end(), "886 clone kept the original permanent skill node at " << static_cast<int>(timing));
        const auto& n = it->second;
        const auto& e = *n.getEffect();
        CHECK(n.getTriggerState() == timing && n.owner() == kOwner && n.source_id_ == kEffect &&
                  n.getRegisteredRound() == cast_round && n.getDurationRounds() == -1 &&
                  n.scope_ == EffectScope::ON_STAGE && n.valid_id_ == ctx.round_effect_valid_id[kOwner] &&
                  !n.once_ && n.kind_ == EffectKind::GENERIC && !n.isRoundEffect() &&
                  !n.isActionOneShot() && !n.isExpired(ctx.roundCount),
              "886 kept the original source, timing, owner, epoch, scope and permanent lifetime");
        CHECK(e.id == kEffect && e.owner == kOwner && e.priority == 0 && e.left_round == -1 &&
                  e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
                  e.args.owned_int_args == std::vector{kOwner} && e.args.owned_vec_offsets == std::vector{0} &&
                  e.args.owned_vec_sizes == std::vector{timing == kTimings[0] ? 1 : 0},
              "the audited DB-cast fn uses distinct owned round/action tags without changing the owner payload");
    }
}

void watcher(const BattleContext& ctx, int id, int cast_round) {
    const auto& watchers = ctx.event_center_.watchers();
    const auto it = watchers.find(id);
    CHECK(watchers.size() == 1 && it != watchers.end() && ctx.event_center_.watch_count(EventType::EVENT_SWAP) == 1,
          "exactly the original EVENT_SWAP handle was retained");
    const auto& w = it->second;
    CHECK(w.type == EventType::EVENT_SWAP && w.owner == kOwner && w.register_round == cast_round &&
              w.duration_rounds == 0 && !w.once && w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 &&
              w.source_effect_id == 0 && w.fn && w.clone_copyable,
          "the value-only watcher kept its original TEAM scope, lifetime and metadata");
}

// Return actual outgoing HP loss. Check natural PP, used move and red-damage events,
// and both swap emissions from the normal input path. No event or effect is injected.
int play(auto& game, Action own, int own_index, Action opp = Action::Skip, int opp_index = 0) {
    const auto& ctx = game.context();
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const std::array actions{own, opp};
    const std::array indices{own_index, opp_index};
    const std::array old_slots{ctx.on_stage[kOwner], ctx.on_stage[kFoe]};
    std::array<int, 2> pp{}, before{}, move_ids{};
    for (int side : {kOwner, kFoe}) {
        const auto& acted_on = actions[side] == Action::ChoosePet ? ctx.seerRobot[side].elfPets[indices[side]] : pet(ctx, side);
        before[side] = acted_on.hp();
        if (actions[side] != Action::SelectSkill) continue;
        const auto& move = pet(ctx, side).skills[indices[side]];
        pp[side] = move.pp;
        move_ids[side] = move.id;
    }
    submit(game, kOwner, own, own_index);
    submit(game, kFoe, opp, opp_index);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "one real FSM turn reached the next fresh decision");
    for (int side : {kOwner, kFoe}) {
        const auto action = actions[side];
        const bool selected = action == Action::SelectSkill, switching = action == Action::ChoosePet;
        CHECK_EQ(ctx.on_stage[side], switching ? indices[side] : old_slots[side], "only a chosen reserve enters");
        if (selected) {
            CHECK_EQ(pet(ctx, side).skills[indices[side]].pp, pp[side] - 1, "real selected move spent PP");
            CHECK(ctx.ws.skill_exec_result[side] == SkillExecResult::HIT, "genuine selected move reached HIT");
            CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
                return e.type == EventType::EVENT_SKILL_USED && e.actor == side && e.skill_id == move_ids[side];
            }), 1, "the tape confirms the actual DB move was used");
        }
        for (const auto type : {EventType::EVENT_SWAP, EventType::EVENT_ENTER_STAGE}) {
            CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
                return e.type == type && e.actor == side && e.target == 1 - side &&
                       e.switch_cause == static_cast<int>(SwitchCause::ACTIVE);
            }), int(switching), "only a real voluntary switch delivers its active swap/enter events");
        }
        const bool attack = selected && pet(ctx, side).skills[indices[side]].type != SkillType::Attribute;
        const int loss = before[1 - side] - pet(ctx, 1 - side).hp();
        CHECK(attack ? loss > 0 : loss == 0, "only a true attack reduced the opposing active pet's HP");
        CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
            return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == side && e.target == 1 - side &&
                   e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount == loss;
        }), int(attack), "HP loss agrees with the delivered normal attack event");
    }
    return before[kFoe] - pet(ctx, kFoe).hp();
}

EffectFn open(Source& fight) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[kCast];
    const auto& effect = check_native(move, kEffect, {kPct});
    CHECK(move.id == kCarrier && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 95 &&
              move.must_hit && move.priority == 0 && move.pp == 40 && move.maxPP == 40 &&
              move.effectBranches().size() == 1 && move.carryEffects.empty() && effect.args.owned_vec_sizes.empty(),
          "28530 is the unsliced complete DB carrier with its original stats and no continuation tag on the cast");
    check_native(pet(ctx, kOwner).skills[kStatus], 4, {5, 100, 1});
    CHECK(ctx.plugin_storage.empty() && ctx.event_center_.watchers().empty(), "no test-created arm or watcher");
    play(fight, Action::SelectSkill, kCast);
    pending(ctx, kPct);
    CHECK_EQ(ctx.ws.defense_ignore_pct[kFoe], kPct, "the actual cast wrote the defender-side formula slot");
    CHECK_EQ(ctx.ws.defense_ignore_pct[kOwner], 0, "the opposite attack lane is not armed");
    return effect.logic;
}

void test_clone() {
    Source mother(fixture(), kSeed), direct(fixture(), kSeed), plain(fixture(), kSeed), switch_direct(fixture(), kSeed);
    const int cast_round = mother.context().roundCount;
    const auto fn = open(mother);
    CHECK(open(direct) == fn && open(switch_direct) == fn, "independent games used the same complete native cast");
    play(plain, Action::Skip, 0);
    const auto& root = mother.context();
    CHECK_EQ(root.event_center_.watchers().size(), 1u, "real cast installed its one persistent listener");
    const int id = root.event_center_.watchers().begin()->first;
    nodes(root, cast_round, fn);
    watcher(root, id, cast_round);
    const StoredCheckpoint parked(root);
    for (const auto timing : kTimings) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p" + std::to_string(kOwner);
        const auto& displayed = parked.state.at("skillEffects").at(key).at("effects");
        CHECK_EQ(std::ranges::count_if(displayed, [&](const auto& e) {
            return e.at("effectId") == kEffect && e.at("sourceId") == kEffect &&
                   e.at("registeredRound") == cast_round && e.at("duration") == -1 &&
                   e.at("args") == nlohmann::json::array({kOwner}) &&
                   e.at("isExpired") == false && e.at("invalidated") == false;
        }), 1, "fullstate shows the original live 886 continuation at each timing");
    }
    parked.matches(direct.context(), "independent whole casts produced the same live decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    pending(replay, kPct);
    nodes(replay, cast_round, fn);
    watcher(replay, id, cast_round);
    parked.matches(replay, "clone retained the actual armed checkpoint");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    // Watcher MUT: remove only this cloned handle here, after admission succeeds.
    play(*sibling, Action::ChoosePet, kReserve);
    pending(other, 0);
    CHECK_EQ(other.ws.defense_ignore_pct[kFoe], 0, "active owner switch removes the effective promise");
    for (const auto timing : kTimings) {
        CHECK(!other.skills_effects.at(timing, kOwner).contains(kNodeKey), "the switched owner's ON_STAGE node was removed");
    }
    watcher(other, id, cast_round);
    play(switch_direct, Action::ChoosePet, kReserve);
    StoredCheckpoint(switch_direct.context()).matches(other, "only the alternate paths switched and cleared their promises");
    CHECK_EQ(play(*sibling, Action::SelectSkill, kRed), play(switch_direct, Action::SelectSkill, kRed),
             "the actual replacement attack agrees with the independently switched direct game");
    pending(other, 0);
    CHECK_EQ(other.ws.defense_ignore_pct[kFoe], 0, "the reserve's real attack did not inherit penetration");
    const StoredCheckpoint switched(other);
    parked.matches(root, "the owner switch did not clear the source promise");
    parked.matches(replay, "the owner switch did not clear the main clone's promise");

    const auto matched = [&](int slot, Action opp, int opp_index, int value) {
        const StoredCheckpoint prior(direct.context());
        const int damage = play(*fork, Action::SelectSkill, slot, opp, opp_index);
        pending(replay, value);
        CHECK_EQ(replay.ws.defense_ignore_pct[kFoe], value, "ROUND_START reasserts the pending slot and a true attack clears it");
        CHECK_EQ(replay.ws.defense_ignore_pct[kOwner], 0, "no penetration ever leaks to the opposite lane");
        nodes(replay, cast_round, fn);
        watcher(replay, id, cast_round);
        prior.matches(direct.context(), "the branch never advances independent direct play");
        CHECK_EQ(play(direct, Action::SelectSkill, slot, opp, opp_index), damage, "clone and direct play gave the same genuine attack damage");
        StoredCheckpoint(direct.context()).matches(replay, "HP, PP, RNG, tape, typed storage and live skill-node metadata match direct play");
        parked.matches(root, "advancing a clone did not change the original arm or battle");
        switched.matches(other, "advancing the main clone did not affect the switched sibling");
        return damage;
    };

    // ROUND_START MUT: erase only its copied node before this genuine non-consuming status move.
    matched(kStatus, Action::ChoosePet, kReserve, kPct);
    play(plain, Action::SelectSkill, kStatus, Action::ChoosePet, kReserve);
    CHECK_EQ(replay.ability_levels[kOwner][5], 1, "a different attribute skill really raised aim without consuming 886");
    CHECK_EQ(replay.on_stage[kFoe], kReserve, "an opposing active swap did not disarm the owner watcher");

    // FIRST_AFTER_ACTION MUT: erase that copied node before the owner's true first attack.
    const int boosted = matched(kRed, Action::Skip, 0, 0);
    CHECK(!replay.is_second_mover(kOwner), "the physical attack used the first AFTER_ACTION path");
    const int baseline = play(plain, Action::SelectSkill, kRed);
    CHECK(boosted > baseline, "the genuine first physical attack ignored defense on the replacement target");
    CHECK_EQ(matched(kRed, Action::Skip, 0, 0), play(plain, Action::SelectSkill, kRed),
             "the next physical attack has no residual defense reduction");

    matched(kCast, Action::Skip, 0, kPct);  // Rearm without replacing the original registrations.
    play(plain, Action::Skip, 0);
    // SECOND_AFTER_ACTION MUT: erase only its copied node after rearming.
    const int boosted_special = matched(kBlue, Action::SelectSkill, 0, 0);
    CHECK(replay.is_second_mover(kOwner), "the foe's native +1 priority exercised the second AFTER_ACTION path");
    const int base_special = play(plain, Action::SelectSkill, kBlue, Action::SelectSkill);
    CHECK(boosted_special > base_special, "the genuine special attack ignored special defense");
    CHECK_EQ(matched(kBlue, Action::SelectSkill, 0, 0), play(plain, Action::SelectSkill, kBlue, Action::SelectSkill),
             "the next special attack has no residual special-defense reduction");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
}
