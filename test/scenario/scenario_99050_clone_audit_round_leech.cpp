// Effect 597: DB move 23373 retains [48,597] with flat args [3,5,8].
// The 48 Ancient immunity and 597 drain are distinct windows. The drain
// primitive asks for FIXED damage and healing of foe max HP / 8 separately:
// capping or losing caster healing does not reduce the fixed damage request.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 23373;
constexpr int kImmune = 48;
constexpr int kDrain = 597;
constexpr int kImmuneRounds = 3;
constexpr int kRounds = 5;
constexpr int kDenom = 8;
constexpr int kOwnerMax = 1000;
constexpr int kInitial = 650;
constexpr int kFoeMax = 1600;
constexpr int kFoeInitial = 1400;
constexpr int kNominal = kFoeMax / kDenom;
constexpr int kClamped = kOwnerMax - kInitial - kNominal;
constexpr int kDance = 20010;
constexpr int kAgility = 20017;
constexpr int kAttack = 10037;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION;
constexpr State kSecond = State::BATTLE_SECOND_AFTER_ACTION;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit caster", {kMove, kDance, kAttack, kAttack, kAttack},
                                    200, 100, kOwnerMax);
    owner.hp() = kInitial;
    auto foe = scenario::make_pet(2, "audit foe", {kAgility, kAttack, kAttack, kAttack, kAttack},
                                  120, 100, kFoeMax);
    foe.hp() = kFoeInitial;
    const auto reserve = scenario::make_pet(3, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                            160, 100, kOwnerMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 && skill.must_hit &&
              skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 10 && skill.carryEffects.empty(),
          "use the entire original DB carrier 23373");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority registers outside the native HIT clauses");
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit != branches.end() && hit->second.size() == 2,
          "retain both DB clauses, in order, with no additional branches");
    const auto original = [](const auto& node, int id, std::initializer_list<int> args) {
        const auto& effect = node.effect;
        const auto& ints = effect.args.owned_int_args;
        return effect.id == id && node.registerState == State::BATTLE_FIRST_SKILL_EFFECT && effect.left_round == 0 &&
               EffectFactory::is_clone_audited(effect) && !Skills::is_parsed_unit_effect(effect) && !effect.args.extra &&
               ints.size() == args.size() + 2 && std::equal(args.begin(), args.end(), ints.begin() + 2);
    };
    CHECK(original(hit->second[0], kImmune, {kImmuneRounds}), "first clause is the complete native [48:3]");
    CHECK(original(hit->second[1], kDrain, {kRounds, kDenom}), "second clause is the complete native [597:5,8]");
    return hit->second[1].effect.logic;
}

void check_immunity(const BattleContext& ctx, int start, bool active) {
    int live = 0;
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id != kImmune || ctx.rule_center_.is_expired(ticket, ctx.roundCount)) continue;
        ++live;
        CHECK(ticket.category == RuleCategory::IMMUNE && ticket.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
                  ticket.tier == static_cast<int>(ImmunityTier::Ancient) && ticket.coverage == coverage_all() &&
                  ticket.anomaly_mask == 0 && ticket.source_owner == kOwner && ticket.target == kOwner &&
                  ticket.scope == EffectScope::ON_STAGE && ticket.register_round == start &&
                  ticket.remaining_rounds == kImmuneRounds && ticket.remaining_counts == 0 &&
                  !ticket.soul && !ticket.anomaly_condition && !ticket.anomaly_roll,
              "the original companion 48 keeps its own three-round Ancient immunity");
    }
    CHECK_EQ(live, active ? 1 : 0, "the native 48 window is independent of the 597 drain window");
}

const ContinuousEffect* find_tick(const BattleContext& ctx, State timing, bool live_only) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() != kDrain || node.isActionOneShot()) continue;
        if (live_only && (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner])) continue;
        CHECK(!found, "there is only one 597 tick per timing and owner");
        found = &node;
    }
    return found;
}

void check_ticks(const BattleContext& ctx, int start, EffectFn cast) {
    const auto* first = find_tick(ctx, kFirst, true);
    CHECK(first, "the live 597 FIRST_AFTER_ACTION node survives clone materialization");
    const auto* second = find_tick(ctx, kSecond, true);
    CHECK(second, "the live 597 SECOND_AFTER_ACTION node survives clone materialization");
    for (const auto* node : {first, second}) {
        const State timing = node == first ? kFirst : kSecond;
        CHECK(node->owner() == kOwner && node->getTriggerState() == timing && node->source_id_ == kDrain &&
                  node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->getRegisteredRound() == start &&
                  node->getDurationRounds() == kRounds && node->isRoundEffect(),
              "both 597 nodes retain their original timing, start, scope, and five-round duration");
        const auto& effect = *node->getEffect();
        CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
               effect.args.owned_int_args == std::vector{kOwner, kFoe, kDenom} &&
               effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{3}),
              "both nodes use the actual audited cast identity and a three-int owned tick slice");
    }
}

void check_no_ticks(const BattleContext& ctx, bool removed) {
    for (State timing : {kFirst, kSecond}) {
        CHECK(!find_tick(ctx, timing, !removed), "neither 597 timing remains active after expiry or switching");
    }
}

void check_display(const Checkpoint& snapshot, int start) {
    const auto& buckets = snapshot.state.at("skillEffects");
    for (State timing : {kFirst, kSecond}) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p" + std::to_string(kOwner);
        CHECK(buckets.contains(key), "fullstate shows each 597 trigger bucket");
        const auto& entries = buckets.at(key).at("effects");
        CHECK(std::any_of(entries.begin(), entries.end(), [start](const auto& e) {
            return e.at("effectId") == kDrain && e.at("sourceId") == kDrain &&
                   e.at("registeredRound") == start && e.at("duration") == kRounds &&
                   e.at("isExpired") == false && e.at("invalidated") == false;
        }), "fullstate exposes the original 597 window at this timing");
    }
}

struct BeforeRound {
    std::size_t begin;
    int owner_hp;
    int foe_hp;

    explicit BeforeRound(const BattleContext& ctx)
        : begin(ctx.tape_.samples().size()), owner_hp(pet(ctx, kOwner).hp()), foe_hp(pet(ctx, kFoe).hp()) {}
};

void check_round(const BattleContext& ctx, BeforeRound before, int skill_id, State timing, int drain, int heal,
                 int expected_red = 0) {
    int skills = 0, fixed_hits = 0, heals = 0, red_hits = 0;
    for (std::size_t i = before.begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner) {
                CHECK(e.skill_id == skill_id && e.used_attribute, "the actual owner probe is the requested attribute skill");
                ++skills;
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe) {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::FIXED) && e.amount == drain &&
                          e.state == static_cast<int>(timing), "597 lands the exact fixed drain at the owner's AFTER_ACTION");
                ++fixed_hits;
            } else if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) {
                CHECK(e.amount == heal && e.state == static_cast<int>(timing), "597 reports actual healing at the same timing");
                ++heals;
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner) {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount == expected_red &&
                          e.state == static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE), "the foe's real red hit opens the deficit before 597");
                ++red_hits;
            }
        }
    }
    CHECK_EQ(skills, skill_id > 0 ? 1 : 0, "skipping is not a skill use");
    CHECK_EQ(fixed_hits, drain > 0 ? 1 : 0, "one fixed drain per qualifying action; none on skip or expiry");
    CHECK_EQ(heals, heal > 0 ? 1 : 0, "no heal event at full HP, on skip, or after expiry");
    CHECK_EQ(red_hits, expected_red > 0 ? 1 : 0, "only the deliberate foe attack causes red damage");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], heal, "the native heal ledger records actual gain, not the requested amount");
    CHECK_EQ(pet(ctx, kOwner).hp(), before.owner_hp - expected_red + heal, "caster HP agrees with the actual damage and heal");
    CHECK_EQ(pet(ctx, kFoe).hp(), before.foe_hp - drain, "foe HP agrees with the actual fixed drain");
}

EffectFn cast_window(Source& source) {
    auto& ctx = source.context();
    const auto cast = check_carrier(pet(ctx, kOwner).skills[0]);
    check_native(pet(ctx, kOwner).skills[1], 4, {0, 100, 2});
    check_native(pet(ctx, kFoe).skills[0], 4, {kSpeed, 100, 2});
    const int round = ctx.roundCount;
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const BeforeRound before(ctx);
    CHECK_EQ(before.owner_hp, kInitial, "a real deficit exists before casting");
    CHECK_EQ(before.foe_hp, kFoeInitial, "foe starts below max, distinguishing max HP / 8 from current HP / 8");
    CHECK_EQ(pet(ctx, kFoe).numericalBase[NumericalPropertyIndex::HP], kFoeMax, "foe has the expected max HP denominator");
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the cast and its real drain completed before the fork");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "the full mixed carrier spent one PP");
    check_round(ctx, before, kMove, kFirst, kNominal, kNominal);
    check_ticks(ctx, round, cast);
    check_immunity(ctx, round, true);
    return cast;
}

void test_window() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto cast = cast_window(mother);
    CHECK(cast_window(direct) == cast, "the independent same-seed FSM ran the same audited carrier");
    const Checkpoint parked(root);
    check_display(parked, start);
    parked.matches(direct.context(), "independent play reached the same mixed-window decision");

    // MUT: skip BattleCloneFieldOrdinal::skills_effects around this fork only.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ticks(replay, start, cast);
    check_immunity(replay, start, true);
    parked.matches(replay, "fork retained both live AFTER_ACTION nodes and the companion ticket");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kOwner], 1, "only the sibling moved to its reserve");
    check_no_ticks(swapped, true);
    check_immunity(swapped, start, false);
    parked.matches(root, "switching did not clear the mother's windows");
    parked.matches(replay, "switching did not clear the replay fork's windows");
    const Checkpoint sibling_parked(swapped);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not change the mother's windows or HP");
        sibling_parked.matches(swapped, "the switched branch stayed independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same seed and real inputs agree after each submission");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "actual heal ledgers also agree");
    };
    const auto advance = [&](Action owner_action, int foe_slot) {
        const int round = replay.roundCount;
        both(kOwner, owner_action, owner_action == Action::SelectSkill ? 1 : 0);
        both(kFoe, Action::SelectSkill, foe_slot);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, round + 1, "one full FSM round completed in both battles");
        check_immunity(replay, start, replay.roundCount < start + kImmuneRounds);
    };
    const int carrier_pp = pet(replay, kOwner).skills[0].pp;

    BeforeRound before(replay);
    advance(Action::SelectSkill, 0);
    CHECK(replay.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "owner acted before the first Agility");
    check_round(replay, before, kDance, kFirst, kNominal, kClamped);
    CHECK_EQ(pet(replay, kOwner).hp(), kOwnerMax, "the cast healed only the remaining 150 despite dealing fixed 200");

    before = BeforeRound(replay);
    advance(Action::Skip, 0);
    check_round(replay, before, -1, kSecond, 0, 0);
    check_ticks(replay, start, cast); // At this decision 48 has expired but 597 has not.

    before = BeforeRound(replay);
    advance(Action::SelectSkill, 0);
    CHECK(replay.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2, "real Agility made the owner act second");
    check_round(replay, before, kDance, kSecond, kNominal, 0); // Full HP does not cancel the fixed hit.
    check_ticks(replay, start, cast);

    before = BeforeRound(replay);
    advance(Action::SelectSkill, 1);
    const int red = replay.ws.raw_attack_damage[kFoe];
    CHECK(red > 0 && red < kNominal, "the foe first created a deficit smaller than the requested heal");
    check_round(replay, before, kDance, kSecond, kNominal, red, red);
    CHECK_EQ(replay.roundCount, start + kRounds, "the fork reached the original five-round expiry");
    check_no_ticks(replay, false);

    before = BeforeRound(replay);
    advance(Action::SelectSkill, 1);
    const int expired_red = replay.ws.raw_attack_damage[kFoe];
    CHECK(expired_red > 0, "the foe created a real deficit after expiry, too");
    check_round(replay, before, kDance, kSecond, 0, 0, expired_red);
    check_no_ticks(replay, true);
    CHECK_EQ(pet(replay, kOwner).skills[0].pp, carrier_pp, "the companion and drain windows were never refreshed by a recast");
    check_ticks(root, start, cast);
    check_immunity(root, start, true);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
