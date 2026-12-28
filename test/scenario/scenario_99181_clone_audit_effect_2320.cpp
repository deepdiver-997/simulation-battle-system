// 2320: full 29197 [191,47,1187,1655,2320]. Wandering control is not
// evidence of an attack seal. A real 28169 count ward blocks Wandering and
// exposes 1187's break; actual 20012 Mist is cast later, not before that break.
#include "clone_audit_harness.h"

#include <abnormal-system/abnormal-types.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 29197, kLead = 10060, kWard = 28169, kBasic = 10037, kMist = 20012, kGrowl = 20002;
constexpr int kEffect = 2320, kDuration = 3, kAttack = 0, kSealTime = 1;
constexpr int kWandering = static_cast<int>(AbnormalStatusId::Wandering);
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;
constexpr State kEnd = State::BATTLE_ROUND_END, kPriority = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr unsigned kSeed = 1234u;
using Pp = std::array<int, 5>;
using Stages = std::array<int, BattleContext::kAbilityLevelSlotCount>;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit owner", {kMove, kLead, kBasic, kBasic, kBasic}, 200, 160, 5700);
    const auto reserve = scenario::make_pet(2, "audit owner reserve", {kLead, kLead, kBasic, kBasic, kBasic}, 180, 160, 5700);
    const auto foe = scenario::make_pet(3, "audit foe", {kWard, kBasic, kMist, kGrowl, kBasic}, 100, 150, 6800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}), SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const BattleContext& ctx, int side) {
    Pp out{};
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = pet(ctx, side).skills[i].pp;
    return out;
}

Stages stages(const BattleContext& ctx, int side) {
    Stages out{};
    std::copy_n(ctx.ability_levels[side], out.size(), out.begin());
    return out;
}

const ContinuousEffect* live(const BattleContext& ctx, State timing, int effect, int owner = kOwner) {
    const auto& nodes = ctx.skills_effects.at(timing, owner);
    const auto key = (static_cast<std::uint64_t>(effect) << 32) | static_cast<std::uint64_t>(effect);
    const auto found = nodes.find(key);
    return found != nodes.end() && !found->second.isExpired(ctx.roundCount) &&
           found->second.valid_id_ == ctx.round_effect_valid_id[owner] ? &found->second : nullptr;
}

const RuleTicket* ticket(const BattleContext& ctx, int effect, int from, int to, RuleCategory category, int subtype = -1) {
    for (const auto& t : ctx.rule_center_.entries()) {
        // SEAL and REFLECT tick down and are erased at zero. Only absolute-window tickets use is_expired().
        if (t.source_effect_id == effect && t.source_owner == from && t.target == to && t.category == category &&
            (subtype < 0 || t.subtype == subtype) &&
            (!is_pure_query_category(category) || !ctx.rule_center_.is_expired(t, ctx.roundCount))) return &t;
    }
    return nullptr;
}

const RuleTicket* seal(const BattleContext& ctx) {
    return ticket(ctx, kEffect, kOwner, kFoe, RuleCategory::SEAL, static_cast<int>(SealKind::SEAL_ATTACK));
}

const RuleTicket* immunity(const BattleContext& ctx, int id, int side, ImmunityType kind) {
    return ticket(ctx, id, side, side, RuleCategory::IMMUNE, static_cast<int>(kind));
}

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 95 &&
          move.must_hit && move.priority == 0 && move.maxPP == 5 && move.pp == 5 && hit.size() == 5 &&
          move.effectBranches().size() == 1 && move.carryEffects.empty() && move.selection_effects().size() == 1 &&
          move.selection_effects()[0].registerState == kPriority && Skills::is_base_priority_effect(move.selection_effects()[0].effect),
          "use the complete original 29197 with its genuine hit rules and assembled priority effect");
    const std::array ids{191, 47, 1187, 1655, kEffect};
    const std::array params{std::vector{0,1,4}, std::vector{0,1,4}, std::vector{0,1,100,kWandering},
                            std::vector{0,1,3,1,1}, std::vector{0,1,3,0,0,0,0,-2,0,1}};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == params[i] && e.args.vec_count == 0 && !e.args.extra &&
              !Skills::is_parsed_unit_effect(e) && EffectFactory::is_clone_audited(e), "preserve genuine native clause " << ids[i]);
    }
}

void check_windows(const BattleContext& ctx, int start) {
    const auto& effects = pet(ctx, kOwner).skills[0].effectBranches().at(SkillExecResult::HIT);
    for (const State timing : {kFirst, kSecond, kEnd}) {
        const int id = timing == kEnd ? 1655 : kEffect;
        const auto* n = live(ctx, timing, id);
        CHECK(n && n->getTriggerState() == timing && n->owner() == kOwner && n->source_id_ == id &&
              n->getDurationRounds() == kDuration && n->getRegisteredRound() == start && n->valid_id_ == ctx.round_effect_valid_id[kOwner] &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_ && n->isRoundEffect(), "retain the original native window and epoch at " << int(timing));
        const auto& e = *n->getEffect();
        const auto expected = id == kEffect ? std::vector{kOwner,kFoe,kAttack,kSealTime} : std::vector{kOwner,kFoe,kDuration,1,1};
        CHECK((e.logic == effects[id == kEffect ? 4 : 3].effect.logic && EffectFactory::is_clone_audited(e) &&
               e.left_round == kDuration && !e.args.extra && e.args.owned_int_args == expected &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{int(expected.size())} &&
               e.args.int_args == e.args.owned_int_args.data()), "original owned tick payload, not a substitute callback");
    }
}

void check_wards(const BattleContext& ctx) {
    const auto* immune = immunity(ctx, 191, kOwner, ImmunityType::ANOMALY);
    const auto* reflect = ticket(ctx, 191, kOwner, kOwner, RuleCategory::REFLECT);
    const auto* drop = immunity(ctx, 47, kOwner, ImmunityType::STAT_DROP);
    CHECK(immune && reflect && drop && immune->tier == static_cast<int>(ImmunityTier::Modern) &&
          immune->scope == EffectScope::ON_STAGE && reflect->scope == EffectScope::ON_STAGE && drop->scope == EffectScope::ON_STAGE &&
          immune->remaining_counts == 0 && reflect->remaining_counts == 0 && drop->remaining_counts == 0,
          "29197 still grants the original stage-bound Modern immunity/reflection and anti-drop tickets");
}

struct Turn {
    std::size_t from;
    int round;
    Stages before_foe;
    int owner_hp;
    int foe_hp;
};

Turn play(auto& game, Action own, int own_slot, Action foe, int foe_slot, bool pp_tick, bool foe_pays = true) {
    const auto& ctx = game.context();
    const Turn t{ctx.tape_.samples().size(), ctx.roundCount, stages(ctx, kFoe), pet(ctx, kOwner).hp(), pet(ctx, kFoe).hp()};
    const int owner_target = own == Action::ChoosePet ? own_slot : ctx.on_stage[kOwner];
    auto owner_pp = pp(ctx, kOwner);
    if (own == Action::ChoosePet) {
        for (std::size_t s = 0; s < owner_pp.size(); ++s) owner_pp[s] = ctx.seerRobot[kOwner].elfPets[owner_target].skills[s].pp;
    }
    auto foe_pp = pp(ctx, kFoe);
    if (own == Action::SelectSkill) --owner_pp[own_slot];
    if (foe == Action::SelectSkill && foe_pays) --foe_pp[foe_slot];
    submit(game, kOwner, own, own_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == t.round + 1 && ctx.on_stage[kOwner] == owner_target, "real commands complete one round and honor any owner switch");
    int pp_events = 0;
    for (std::size_t i = 0; i < foe_pp.size(); ++i) {
        const bool debit = pp_tick && foe_pp[i] > 0;
        if (debit) { --foe_pp[i]; ++pp_events; }
        if (pp_tick) owner_pp[i] = std::min(owner_pp[i] + 1, pet(ctx, kOwner).skills[i].maxPP);
        CHECK_EQ(count_events(ctx, t.from, [=](const auto& e) {
            return e.type == EventType::EVENT_PP_REDUCED && e.actor == -1 && e.target == kFoe && !e.blocked &&
                   e.state == int(kEnd) && e.slot == int(i) && e.amount == 1;
        }), int(debit), "1655's real round-end PP debit is distinct from skill usage");
    }
    CHECK_EQ(count_events(ctx, t.from, [](const auto& e) { return e.type == EventType::EVENT_PP_REDUCED; }), pp_events,
             "no synthetic or extra PP debit on this turn");
    CHECK(pp(ctx, kOwner) == owner_pp && pp(ctx, kFoe) == foe_pp,
          "actual PP reconciles costs, per-slot 1655 debit and self restore, or the absence of 1655");
    return t;
}

int used(const BattleContext& ctx, const Turn& t, int side, int id) {
    return count_events(ctx, t.from, [=](const auto& e) { return e.type == EventType::EVENT_SKILL_USED && e.actor == side && e.skill_id == id; });
}

int red_events(const BattleContext& ctx, const Turn& t, int attacker) {
    return count_events(ctx, t.from, [=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == attacker && e.target == 1 - attacker &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount > 0;
    });
}

bool blocked_by_2320(const BattleEvent& e) {
    return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kOwner && e.target == kFoe &&
           e.amount == kEffect && e.blocked && e.grant_id > 0;
}

void check_drop(const BattleContext& ctx, const Turn& turn, bool drop) {
    auto expected = turn.before_foe;
    if (drop) --expected[kAttack];
    const State timing = ctx.is_second_mover(kOwner) ? kSecond : kFirst;
    CHECK_EQ(count_events(ctx, turn.from, [=](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.actor == -1 && e.target == kFoe && e.stat_index == kAttack &&
               e.level_delta == -1 && e.level_after == expected[kAttack] && e.state == int(timing);
    }), int(drop), "2320 produced the expected actual Attack decline at the owner's AFTER_ACTION");
    CHECK(stages(ctx, kFoe) == expected && std::ranges::equal(expected, ctx.ws.view_levels[kFoe]),
          "the original fixed slot 0 decline (or no decline) reconciles real stages and views");
    if (drop) CHECK(!seal(ctx) && count_events(ctx, turn.from, blocked_by_2320) == 0, "successful decline neither grants nor resolves an attack seal");
}

int prepare(Source& game) {
    const auto& ctx = game.context();
    check_carrier(ctx);
    check_native(pet(ctx, kFoe).skills[2], 47, {5});
    CHECK(pet(ctx, kFoe).skills[2].id == kMist, "the optional immunity path uses intact 20012 Mist");
    const auto& ward_move = pet(ctx, kFoe).skills[0];
    const auto& hit = ward_move.effectBranches().at(SkillExecResult::HIT);
    CHECK((ward_move.id == kWard && hit.size() == 3 && hit[0].effect.id == 585 && hit[1].effect.id == 1440 &&
           hit[1].effect.args.owned_int_args == std::vector{0,1,1} && hit[2].effect.id == 843),
          "the entire 28169 is present, including the count ward and the actual timed priority coeffect");
    const auto prep = play(game, Action::SelectSkill, 1, Action::SelectSkill, 0, false);
    const auto* ward = immunity(ctx, 1440, kFoe, ImmunityType::ANOMALY);
    CHECK(used(ctx, prep, kOwner, kLead) == 1 && red_events(ctx, prep, kOwner) == 1 && pet(ctx, kOwner).skills[1].pp == 19 &&
          used(ctx, prep, kFoe, kWard) == 1 && ward && ward->tier == int(ImmunityTier::Modern) &&
          ward->remaining_counts == 1 && ward->remaining_rounds == 0 && ward->scope == EffectScope::ON_STAGE &&
          live(ctx, kPriority, 843, kFoe), "real prep pays PP and gives the foe one stage-bound anomaly count plus a breakable 843 window");
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const auto cast = play(game, Action::SelectSkill, 0, Action::SelectSkill, 1, true);
    CHECK(ctx.is_second_mover(kOwner) && used(ctx, cast, kOwner, kMove) == 1 && used(ctx, cast, kFoe, kBasic) == 1 &&
          red_events(ctx, cast, kFoe) == 1 && pet(ctx, kOwner).hp() < cast.owner_hp,
          "real 843 order let the foe actually attack, then 29197 cast second");
    CHECK_EQ(count_events(ctx, cast.from, [](const auto& e) {
        return e.actor == kOwner && e.target == kFoe && e.amount == kWandering && e.type == EventType::EVENT_ANOMALY_IMMUNED;
    }), 1, "full 1187 tried Wandering and was genuinely stopped by the real count ward");
    CHECK_EQ(count_events(ctx, cast.from, [](const auto& e) {
        return e.actor == kOwner && e.target == kFoe && e.type == EventType::EVENT_BREAK;
    }), 1, "1187 fallback broke a real live opposing round effect");
    CHECK(!ctx.has_active_abnormal_status(kFoe, kWandering) && !immunity(ctx, 1440, kFoe, ImmunityType::ANOMALY) &&
          !live(ctx, kPriority, 843, kFoe) && ctx.round_effect_valid_id[kFoe] == epoch + 1,
          "1440 was spent before the break; the living 843 node, not the count ward, was breakable");
    const auto& tape = ctx.tape_.samples();
    int ward_seq = -1, decline_seq = -1;
    for (std::size_t i = cast.from; i < tape.size(); ++i) {
        for (const auto& e : tape[i].events) {
            if (e.type == EventType::EVENT_ANOMALY_IMMUNED && e.target == kFoe) ward_seq = tape[i].seq;
            if (e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == kAttack) decline_seq = tape[i].seq;
        }
    }
    CHECK(ward_seq > 0 && decline_seq > ward_seq, "ward failure and 1187 break precede the genuine 2320 decline");
    check_drop(ctx, cast, true);
    CHECK(pet(ctx, kOwner).skills[0].pp == 5 && pet(ctx, kOwner).skills[1].pp == 20 && pet(ctx, kFoe).skills[1].pp == 18,
          "1655 restores the cast cost and the real prep deficit, and adds a debit to the foe attack's normal PP cost");
    const int start = cast.round + 1;
    check_windows(ctx, start);
    check_wards(ctx);
    std::cout << "2320: cast r" << cast.round << " SECOND_AFTER_ACTION Attack " << cast.before_foe[kAttack] << " -> "
              << ctx.ability_levels[kFoe][kAttack] << "; two live nodes start r" << start << "; 1440 used and 843 broken" << std::endl;
    return start;
}

void compare(const BattleContext& want, const BattleContext& got, const char* label) {
    Checkpoint(want).matches(got, label);
    CHECK(want.rng().draw_count() == got.rng().draw_count() && want.abnormal_status_end_round == got.abnormal_status_end_round,
          label << ": raw timers and exact RNG draw count");
    for (int side = 0; side < 2; ++side) {
        CHECK(std::ranges::equal(want.ws.view_levels[side], got.ws.view_levels[side]), label << ": exact stage views");
    }
}

void attack_under_seal(auto& game, bool trigger, bool blocked, bool pp_tick) {
    const auto& ctx = game.context();
    CHECK(!ctx.has_any_active_abnormal_status(kFoe), "the foe is not Wandering or otherwise controlled");
    const int old_grant = seal(ctx) ? seal(ctx)->source_id : 0;
    const auto t = play(game, trigger ? Action::SelectSkill : Action::Skip, 1, Action::SelectSkill, 1, pp_tick);
    check_drop(ctx, t, false);
    CHECK_EQ(used(ctx, t, kFoe, kBasic), 1, "the foe actually attempts the authentic attack even when cast into the seal");
    CHECK_EQ(count_events(ctx, t.from, blocked_by_2320), int(blocked), "an actual source-2320 armor resolution, never a control skip, proves the attack seal");
    CHECK_EQ(count_events(ctx, t.from, [](const auto& e) { return e.type == EventType::EVENT_SKILL_INVALID && e.actor == kFoe; }),
             int(blocked), "genuine attack validity follows the 2320 ticket");
    CHECK(red_events(ctx, t, kFoe) == int(!blocked) && (blocked ? pet(ctx, kOwner).hp() == t.owner_hp : pet(ctx, kOwner).hp() < t.owner_hp),
          "blocked attack spends PP but deals no red; after expiry it really lands");
    const auto* current = seal(ctx);
    if (trigger) {
        CHECK(current && current->remaining_rounds == kSealTime && current->remaining_counts == 0 && !current->penetrable &&
              current->scope == EffectScope::ON_STAGE && current->source_slot == ctx.on_stage[kOwner] && !current->condition &&
              current->source_id != old_grant && immunity(ctx, 47, kFoe, ImmunityType::STAT_DROP),
              "real Mist prevents the decline and leaves original rounds+1 attack-only seal alive for one further round");
        CHECK_EQ(count_events(ctx, t.from, [=](const auto& e) {
            return blocked_by_2320(e) && e.grant_id == current->source_id;
        }), 1, "the same-turn block actually used the exact new seal handle");
    } else {
        CHECK(!current, "no owner use means no refresh; the seal expires at its real boundary");
        if (blocked) CHECK_EQ(count_events(ctx, t.from, [=](const auto& e) {
            return blocked_by_2320(e) && e.grant_id == old_grant;
        }), 1, "next-round block used the original surviving handle, not a new seal");
    }
    std::cout << "2320: r" << t.round << " real foe attack " << (blocked ? "blocked by 2320" : "landed")
              << "; Mist fallback " << trigger << std::endl;
}

void test() {
    Source mother(fixture(), kSeed), straight(fixture(), kSeed);
    const int start = prepare(mother);
    CHECK_EQ(prepare(straight), start, "independent same-seed actual ward and cast reached identical start round");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    for (State timing : {kFirst, kSecond}) {
        const auto key = std::to_string(int(timing)) + "_p0";
        CHECK(std::ranges::any_of(parked.state.at("skillEffects").at(key).at("effects"), [](const auto& row) {
            return row.at("effectId") == kEffect && row.at("duration") == kDuration && row.at("scope") == 0 && row.at("isExpired") == false;
        }), "fullstate exposes each native live 2320 node");
    }
    compare(root, straight.context(), "same seeded real decline and full coeffects before cloning");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_windows(replay, start);
    check_wards(replay);
    compare(root, replay, "real post-decline live nodes, stages, PP, tickets, HP, RNG and tape cloned");
    std::cout << "2320: both live nodes admitted" << std::endl;

    auto switched = mother.clone();
    const auto& other = switched->context();
    const auto sw = play(*switched, Action::ChoosePet, 1, Action::SelectSkill, 1, false);
    check_drop(other, sw, false);
    CHECK(other.on_stage[kOwner] == 1 && other.round_effect_valid_id[kOwner] != root.round_effect_valid_id[kOwner] &&
          !live(other, kFirst, kEffect) && !live(other, kSecond, kEffect) && !live(other, kEnd, 1655) &&
          used(other, sw, kFoe, kBasic) == 1 && red_events(other, sw, kFoe) == 1 && !seal(other),
          "real owner switch invalidates the stage windows; the uncontrolled foe can still hit");
    const auto sw_attack = play(*switched, Action::SelectSkill, 1, Action::Skip, 0, false);
    check_drop(other, sw_attack, false);
    CHECK(red_events(other, sw_attack, kOwner) == 1, "replacement pet's real attack did not inherit 2320");
    const Checkpoint switched_checkpoint(other);
    parked.matches(root, "switch did not modify the parked source");

    const auto paired = [&](auto& fork_game, Source& direct, auto action, const char* label) {
        const Checkpoint before(direct.context());
        action(fork_game);
        before.matches(direct.context(), "clone actions cannot advance independent source inputs");
        action(direct);
        compare(direct.context(), fork_game.context(), label);
        parked.matches(root, "continuing a clone did not modify the parked source");
        switched_checkpoint.matches(other, "the switch sibling remains independent");
    };
    paired(*fork, straight, [](auto& game) {
        const auto& ctx = game.context();
        const auto t = play(game, Action::SelectSkill, 1, Action::SelectSkill, 1, true);
        CHECK(!ctx.is_second_mover(kOwner) && red_events(ctx, t, kFoe) == 1 && red_events(ctx, t, kOwner) == 1,
              "both sides actually hit after the earlier ward failure stripped foe priority");
        check_drop(ctx, t, true);
    }, "same-seed first-mover continuation applies a second real decline");
    paired(*fork, straight, [](auto& game) {
        const auto t = play(game, Action::Skip, 0, Action::Skip, 0, true);
        check_drop(game.context(), t, false);
        CHECK(!seal(game.context()), "real skip neither weakens nor seals, although 1655 still ticks");
    }, "same-seed nonuse only advances the coeffect PP window");
    paired(*fork, straight, [=](auto& game) {
        const auto& ctx = game.context();
        CHECK_EQ(ctx.roundCount, start + kDuration - 1, "native last eligible round");
        CHECK(immunity(ctx, 47, kOwner, ImmunityType::STAT_DROP), "29197's 47 is still active at the start of the last eligible round");
        const int own_attack = ctx.ability_levels[kOwner][kAttack];
        const auto t = play(game, Action::SelectSkill, 1, Action::SelectSkill, 3, true);
        check_drop(ctx, t, true);
        CHECK(used(ctx, t, kFoe, kGrowl) == 1 && ctx.ability_levels[kOwner][kAttack] == own_attack,
              "genuine opposing Growl tried to drop Attack but original 47 prevented it");
        CHECK(!live(ctx, kFirst, kEffect) && !live(ctx, kSecond, kEffect) && !live(ctx, kEnd, 1655),
              "both 2320 nodes and 1655 naturally expire together");
    }, "same-seed real last tick and expiry");
    paired(*fork, straight, [](auto& game) {
        const auto t = play(game, Action::SelectSkill, 1, Action::SelectSkill, 1, false);
        check_drop(game.context(), t, false);
        CHECK(red_events(game.context(), t, kFoe) == 1 && !seal(game.context()), "past expiry there is no decline or attack seal");
    }, "same-seed real attack after expiry neither drops nor changes PP beyond use costs");
    const Checkpoint continued(replay);

    Source mist_straight(fixture(), kSeed);
    CHECK_EQ(prepare(mist_straight), start, "independent same-seed straight fallback fixture");
    auto mist = mother.clone();
    paired(*mist, mist_straight, [](auto& game) {
        const auto& ctx = game.context();
        const auto t = play(game, Action::Skip, 0, Action::SelectSkill, 2, true);
        check_drop(ctx, t, false);
        CHECK(used(ctx, t, kFoe, kMist) == 1 && immunity(ctx, 47, kFoe, ImmunityType::STAT_DROP) && !seal(ctx),
              "genuine 20012 supplies Mist after 1187 already resolved; an owner skip does not seal");
    }, "same-seed real Mist creation");
    paired(*mist, mist_straight, [](auto& game) { attack_under_seal(game, true, true, true); },
           "same-seed Mist failure grants and resolves the exact fallback seal");
    std::string error;
    auto attribute = mist->clone(error);
    CHECK(attribute, "the real live Mist and attack-seal decision also admits cloning: " << error);
    const auto a = play(*attribute, Action::Skip, 0, Action::SelectSkill, 2, true);
    CHECK(used(attribute->context(), a, kFoe, kMist) == 1 &&
          count_events(attribute->context(), a.from, blocked_by_2320) == 0 &&
          count_events(attribute->context(), a.from, [](const auto& e) { return e.type == EventType::EVENT_SKILL_INVALID; }) == 0,
          "a real attribute move still works through the attack-only seal");
    paired(*mist, mist_straight, [](auto& game) { attack_under_seal(game, false, true, true); },
           "same-seed original ticket alone blocks next round and expires without refresh");
    paired(*mist, mist_straight, [](auto& game) { attack_under_seal(game, false, false, false); },
           "same-seed unsealed actual attack is restored");
    continued.matches(replay, "the distinct Mist path did not mutate the paired decline path");
}

void test_unwarded() {
    Source game(fixture(), kSeed);
    const auto& ctx = game.context();
    check_carrier(ctx);
    const auto t = play(game, Action::SelectSkill, 0, Action::SelectSkill, 1, true, false);
    check_drop(ctx, t, true);
    CHECK(ctx.has_active_abnormal_status(kFoe, kWandering) && !seal(ctx) &&
          count_events(ctx, t.from, [](const auto& e) {
              return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kWandering;
          }) == 1 && used(ctx, t, kFoe, kBasic) == 0 && red_events(ctx, t, kFoe) == 0 &&
          count_events(ctx, t.from, blocked_by_2320) == 0,
          "unwarded 1187 really controls the foe with Wandering: no action is not proof of a seal");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
    test_unwarded();
}
