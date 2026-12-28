// Effect 993: complete SQLite 26000 [993,532,843] / [1,2 | 4,3 | 2,2].
// Live Burn is established by real 37448's already clone-admitted parsed 1907
// roots (scenario_battle_clone_db_effect); no second native audit is needed.
// 993 applies one +1 pass, then another only if the foe has effective Burn
// at cast time. Check the inactive but not-yet-cleared timer boundary as well.
#include "clone_audit_harness.h"

#include <effects/burn_perception.h>
#include <effects/effect_unit.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 26000;
constexpr int kIgnite = 37448;
constexpr int kAttack = 10037;
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kHp = 2400;
constexpr int kDeficit = 750;
constexpr int kHealLimit = kHp / 3;
constexpr int kBurnTick = kHp / 8;
constexpr int kSlots = BattleContext::kAbilityLevelSlotCount;
constexpr unsigned int kSeed = 5u;
constexpr State kSkill = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr State kPriority = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr State kAfter1 = State::BATTLE_FIRST_AFTER_ACTION;
constexpr State kAfter2 = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit caster", {kMove, kIgnite, kAttack, kAttack, kAttack}, 220, 100, kHp);
    owner.hp() = kHp - kDeficit;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack}, 140, 85, kHp);
    const auto foe = scenario::make_pet(3, "audit opponent", {kAttack, kAttack, kAttack, kAttack, kAttack}, 100, 120, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active_pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carrier(const Skills& move) {
    const auto& branches = move.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 100 &&
              move.must_hit && move.maxPP == 5 && move.carryEffects.empty() &&
              branches.size() == 1 && hit != branches.end() && hit->second.size() == 3,
          "use the whole unmodified 26000 with its complete native HIT chain");
    const auto clause = [&](int i, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[i];
        const auto& e = node.effect;
        const auto& ints = e.args.owned_int_args;
        CHECK(node.registerState == kSkill && e.id == id && e.left_round == 0 &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  ints.size() == payload.size() + 2 && std::equal(payload.begin(), payload.end(), ints.begin() + 2),
              "keep audited native clause and exact DB arguments for " << id);
    };
    clause(0, 993, {1, kBurn});
    clause(1, 532, {4, 3});
    clause(2, 843, {2, 2});
}

void check_ignite(const Skills& move) {
    constexpr std::array<int, 4> status{static_cast<int>(AbnormalStatusId::Paralysis), kBurn,
        static_cast<int>(AbnormalStatusId::Silence), static_cast<int>(AbnormalStatusId::Flammable)};
    const auto& branches = move.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    const auto units = move.parsed_units();
    CHECK(move.id == kIgnite && move.type == SkillType::Special && move.power == 150 &&
              move.accuracy == 97 && !move.must_hit && move.carryEffects.empty() &&
              branches.size() == 1 && hit != branches.end() && hit->second.size() == status.size() &&
              units.size() == status.size(), "37448 retains all four ordinary DB-backed parsed roots");
    for (std::size_t i = 0; i < status.size(); ++i) {
        const auto& node = hit->second[i];
        const auto& e = node.effect;
        const auto& ref = e.args.parsed_unit;
        CHECK((node.registerState == kSkill && e.id == 1907 && e.left_round == 0 &&
                  Skills::is_parsed_unit_effect(e) && !e.args.extra && ref.program &&
                  ref.root_index == static_cast<int>(i) && ref.program->unit_at(ref.root_index) == &units[i] &&
                  e.args.owned_int_args == std::vector{0, 1, 25, status[i]} &&
                  units[i].primary_tag == PrimitiveTag::Anomaly && units[i].target == 1 &&
                  units[i].param0 == status[i] && units[i].param1 == 2 && units[i].chance_value == 25),
              "all four parsed clauses preserve their original status, chance, and root order");
    }
}

void check_levels(const BattleContext& ctx, int level) {
    for (int stat = 0; stat < kSlots; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat], level, "authoritative caster stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kOwner][stat], level, "caster stage view in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kFoe][stat], 0, "opponent stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kFoe][stat], 0, "opponent stage view in slot " << stat);
    }
}

void check_window(const BattleContext& ctx, State timing, int id, int start, int duration, bool expected) {
    int live = 0;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() != id || !node.isRoundEffect() || node.isActionOneShot() ||
            node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        ++live;
        CHECK(node.owner() == kOwner && node.source_id_ == id && node.scope_ == EffectScope::ON_STAGE &&
                  node.getRegisteredRound() == start && node.getDurationRounds() == duration,
              "the companion tick retains its native timing, owner, and start round: " << id);
    }
    CHECK_EQ(live, expected ? 1 : 0, "live companion node count for " << id);
}

void check_windows(const BattleContext& ctx, int cast_round, bool expected = true) {
    check_window(ctx, kAfter1, 532, cast_round, 4, expected);
    check_window(ctx, kAfter2, 532, cast_round, 4, expected);
    check_window(ctx, kPriority, 843, cast_round + 1, 2, expected);
}

int uses(const BattleContext& ctx, std::size_t begin, int side, int id) {
    return count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == side && e.skill_id == id;
    });
}

int burn_ticks(const BattleContext& ctx, std::size_t begin) {
    return count_events(ctx, begin, [](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.damage_kind != static_cast<int>(DamageKind::TRUE_DMG)) return false;
        CHECK(e.actor == kFoe && e.target == kFoe && e.amount == kBurnTick &&
                  e.state == static_cast<int>(State::BATTLE_SECOND_ACTION_START),
              "the target's real Burn deals its own action-start true damage, not 532 pink damage");
        return true;
    });
}

int prepare(Source& source, bool ignite) {
    const auto& ctx = source.context();
    const auto& pet = active_pet(ctx, kOwner);
    check_carrier(pet.skills[0]);
    check_ignite(pet.skills[1]);
    check_levels(ctx, 0);
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    auto rng = ctx.rng();
    if (ignite) {
        CHECK_EQ(rng.next() % 100, 35, "the natural 97-accuracy attack hits");
        for (int expected : {45, 24, 96, 56}) {
            CHECK_EQ(rng.next() % 100, expected, "seed 5 passes only the second parsed 25% gate (Burn)");
        }
        rng.next(); // Ordinary red variance after the four parsed gates.
    }
    submit(source, kOwner, ignite ? Action::SelectSkill : Action::Skip, 1);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the setup completed one real round on both arms");
    CHECK_EQ(uses(ctx, begin, kOwner, kIgnite), ignite ? 1 : 0, "the real parsed carrier creates Burn only in the live arm");
    CHECK(ctx.rng().state() == rng.state() && ctx.rng().draw_count() == rng.draw_count(),
          "Burn setup consumed exactly accuracy, four parsed gates, and red variance when used");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        if (e.type != EventType::EVENT_ANOMALY_APPLIED) return false;
        CHECK(e.actor == kOwner && e.target == kFoe && e.amount == kBurn,
              "only 37448's Burn clause fired, not its other three anomalies");
        return true;
    }), ignite ? 1 : 0, "the setup's actual Burn application count");
    CHECK_EQ(burn_ticks(ctx, begin), ignite ? 1 : 0, "the foe has a true action-start Burn tick only in the live arm");
    CHECK_EQ(ctx.abnormal_status_end_round[kFoe][kBurn], ignite ? round + 2 : 0, "the native timer was written only by the real cast");
    CHECK(is_burn_effective(&ctx, kFoe) == ignite && !is_burn_effective(&ctx, kOwner), "only the intended target can be burned");
    CHECK_EQ(pet.hp(), kHp - kDeficit, "the setup left the caster wounded so 532 is observable");
    return round + 2;
}

void play_round(auto& battle, int slot, int old_level, int passes, bool burned, bool foe_attacks, auto&& advance) {
    const auto& ctx = battle.context();
    const bool casts_993 = slot == 0;
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const int hp = active_pet(ctx, kOwner).hp();
    const int foe_hp = active_pet(ctx, kFoe).hp();
    const int pp = active_pet(ctx, kOwner).skills[slot].pp;
    const int heal = std::min(kHealLimit, kHp - hp);
    check_levels(ctx, old_level);
    CHECK(is_burn_effective(&ctx, kFoe) == burned && !is_burn_effective(&ctx, kOwner),
          "the intended target's actual active Burn condition immediately before 993");
    CHECK_EQ(passes, casts_993 ? (burned ? 2 : 1) : 0, "only 26000 can boost, with a second native pass if Burn is live");
    advance(kOwner, Action::SelectSkill, slot);
    advance(kFoe, foe_attacks ? Action::SelectSkill : Action::Skip, 0);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "each action pair completed a round");
    CHECK_EQ(active_pet(ctx, kOwner).skills[slot].pp, pp - 1, "the selected DB move actually spent PP");
    CHECK_EQ(uses(ctx, begin, kOwner, casts_993 ? kMove : kAttack), 1, "the intended full carrier or follow-up attack was used");
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "the caster acted first before any opposing attack");
    check_levels(ctx, old_level + passes);
    if (casts_993) check_windows(ctx, round);
    CHECK_EQ(burn_ticks(ctx, begin), burned ? 1 : 0, "only a still-active Burn deals an action-start segment");

    std::array<int, kSlots> increments{};
    int heals = 0;
    int pinks = 0;
    int percent = 0;
    int owner_red = 0;
    int foe_red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_STAT_CHANGED) {
                CHECK(e.target == kOwner && e.stat_index >= 0 && e.stat_index < kSlots &&
                          e.level_delta == 1 && e.state == static_cast<int>(kSkill) && heals == 0,
                      "993 applies distinct +1 passes during SKILL_EFFECT, before the companion heal");
                ++increments[e.stat_index];
                CHECK_EQ(e.level_after, old_level + increments[e.stat_index], "each pass takes effect one level at a time");
            } else if (e.type == EventType::EVENT_HEAL_RESTORED) {
                ++heals;
                CHECK(e.actor == -1 && e.target == kOwner && e.amount == heal && heal > 0 &&
                          e.state == static_cast<int>(kAfter1), "532 heals the actual HP deficit at after-action timing");
            } else if (e.type == EventType::EVENT_TAKE_PINK_DAMAGE) {
                ++pinks;
                CHECK(e.actor == kOwner && e.target == kFoe && e.amount == heal && heals == 1 &&
                          e.state == static_cast<int>(kAfter1), "532's pink event matches actual healing and follows it");
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE) {
                if (e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE)) {
                    ++percent;
                    CHECK(e.actor == kOwner && e.target == kFoe && e.amount == heal && heals == 1,
                          "532's generic damage event stays in the specified-value percent tier");
                } else if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                    CHECK(e.amount > 0, "any red segment actually landed");
                    if (e.actor == kOwner && e.target == kFoe) owner_red += e.amount;
                    else if (e.actor == kFoe && e.target == kOwner) foe_red += e.amount;
                    else CHECK(false, "red damage went to an unintended side");
                }
            }
        }
    }
    for (int n : increments) CHECK_EQ(n, passes, "all six slots get a base and, under Burn, a separate second +1");
    CHECK_EQ(heals, heal > 0 ? 1 : 0, "532 performs exactly one heal if there is a deficit");
    CHECK_EQ(pinks, heals, "no healing means no companion pink damage");
    CHECK_EQ(percent, heals, "the generic percent-damage ledger has the same segment count");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], heal, "the actual companion heal remains in the decision ledger");
    CHECK(casts_993 ? owner_red == 0 : owner_red > 0, "only the plain follow-up attack contributes caster red damage");
    CHECK(foe_attacks ? foe_red > 0 : foe_red == 0, "the opponent wounds the caster only on its chosen attack round");
    CHECK_EQ(active_pet(ctx, kOwner).hp(), hp + heal - foe_red, "caster HP reconciles the 532 gain and any later red loss");
    CHECK_EQ(active_pet(ctx, kFoe).hp(), foe_hp - owner_red - heal - (burned ? kBurnTick : 0),
             "foe HP reconciles distinct red, 532 pink, and Burn true segments");
}

void first_boost(Source& source, bool burned) {
    play_round(source, 0, 0, burned ? 2 : 1, burned, false,
               [&](int side, Action action, int slot) { submit(source, side, action, slot); });
}

void test_burn_boost() {
    Source unburned(fixture(), kSeed);
    prepare(unburned, false);
    first_boost(unburned, false);

    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const int burn_end = prepare(mother, true);
    CHECK_EQ(prepare(direct, true), burn_end, "independent seeded FSM put real Burn on the same round boundary");
    first_boost(mother, true);
    first_boost(direct, true);
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "same-seed post-Burn-boost decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][kAbilityLevelIndexHit], 2,
             "993 clone materialized the Burn-doubled Accuracy stage in ability_levels");
    check_levels(replay, 2);
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kBurn], burn_end, "the historical Burn end round is retained in the fork");
    parked.matches(replay, "fork retained the boost, heal/priority windows, and ordered tape");
    const auto visible_window = [&](State timing, int id) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
        const auto& effects = parked.state.at("skillEffects").at(key).at("effects");
        return std::ranges::any_of(effects, [id](const auto& e) {
            return e.at("effectId") == id && e.at("sourceId") == id &&
                   e.at("isExpired") == false && e.at("invalidated") == false;
        });
    };
    CHECK(visible_window(kAfter1, 532) && visible_window(kPriority, 843),
          "the matching cloned fullstate exposes both live companion effects");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling switched to the reserve");
    check_levels(switched, 0);
    check_windows(switched, burn_end - 1, false);
    parked.matches(ctx, "the sibling's switch did not change the mother's stages or windows");
    parked.matches(replay, "the sibling's switch did not change the replay fork");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "replay did not advance the independent FSM");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "993 replay agrees with independent seeded play after each input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "the raw Burn timer and all other anomaly slots agree after each input");
        parked.matches(ctx, "continuing did not advance the mother");
        sibling_parked.matches(switched, "continuing did not advance the switched sibling");
        check_levels(ctx, 2);
        check_levels(switched, 0);
    };
    CHECK_EQ(replay.roundCount, burn_end, "the first replay decision is at the exact expiry boundary");
    CHECK(!replay.has_active_abnormal_status(kFoe, kBurn) && !is_burn_effective(&replay, kFoe),
          "a nonzero historical timer at its end round is not effective Burn");
    const auto expiry_begin = replay.tape_.samples().size();
    play_round(*fork, 0, 2, 1, false, true, both);
    CHECK_EQ(count_events(replay, expiry_begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_EXPIRED && e.actor == -1 && e.target == kFoe && e.amount == kBurn;
    }), 1, "the inactive raw Burn is cleared only later, at natural round-end expiry");
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kBurn], 0, "the expiry step cleared the raw timer");
    CHECK_EQ(replay.ws.preemptive_level[kOwner], 2, "843 from the first cast is active during the first replay round");
    CHECK(active_pet(replay, kOwner).hp() < kHp, "the opponent actually opened a new deficit after the recast");
    play_round(*fork, 2, 3, 0, false, false, both);
    CHECK_EQ(replay.ws.preemptive_level[kOwner], 2, "843 from the recast is active on the second replay round");
    CHECK_EQ(active_pet(replay, kOwner).hp(), kHp, "532 healed and dealt equal pink damage on a plain follow-up attack");
    fresh_decision(direct.context());
    check_levels(direct.context(), 3);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_burn_boost();
}
