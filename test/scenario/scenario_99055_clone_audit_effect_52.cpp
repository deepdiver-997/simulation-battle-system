// Effect 52: DB move 20498 is sole [52:2]. The alternative 15673 [52:1]
// expires by the first legal post-cast fork, so it is not a live-node fixture.
// Audit the production behavior: FIRST_BEFORE_SKILL_HIT only runs for the
// first mover, including an attribute move, and grants a one-round SEAL_ALL.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 20498;
constexpr int kEffect = 52;
constexpr int kRounds = 2;
constexpr int kQuick = 11043;
constexpr int kAttack = 10037;
constexpr int kDance = 20010;
constexpr int kAgility = 20017;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr State kTiming = State::BATTLE_FIRST_BEFORE_SKILL_HIT;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture(bool early) {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kQuick, kDance, kAttack, kAttack},
                                           early ? 300 : 100, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                            150, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit foe", {kAttack, kAgility, kAttack, kAttack, kAttack},
                                        200, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.must_hit && skill.power == 0 &&
              skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 1 && skill.carryEffects.empty(),
          "use the full original DB carrier 20498 without options or overrides");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is registered at selection");
    const auto& effect = check_native(skill, kEffect, {kRounds});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the only native HIT clause casts after the same round's first BEFORE_SKILL_HIT timing");
    return effect.logic;
}

const ContinuousEffect* find_tick(const BattleContext& ctx, bool live_only) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        (void)key;
        if (node.getEffectId() != kEffect || node.isActionOneShot()) continue;
        if (live_only && (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner])) continue;
        CHECK(!found, "only one 52 node in the owner's first-before-hit bucket");
        found = &node;
    }
    return found;
}

void check_tick(const BattleContext& ctx, int start, EffectFn cast) {
    const auto* node = find_tick(ctx, true);
    CHECK(node, "the live 52 FIRST_BEFORE_SKILL_HIT node survives clone materialization");
    CHECK(node->owner() == kOwner && node->getTriggerState() == kTiming && node->source_id_ == kEffect &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->getRegisteredRound() == start &&
              node->getDurationRounds() == kRounds && node->isRoundEffect(),
          "52 keeps the original first/second cast window and stage scope");
    const auto& effect = *node->getEffect();
    CHECK((effect.logic == cast && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe} &&
           effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{2}),
          "52's runtime node uses the actual audited cast identity and two-int owned tick tag");
}

void check_display(const Checkpoint& snapshot, int start) {
    const auto key = std::to_string(static_cast<int>(kTiming)) + "_p" + std::to_string(kOwner);
    const auto& buckets = snapshot.state.at("skillEffects");
    CHECK(buckets.contains(key), "fullstate contains the first-before-hit bucket");
    const auto& entries = buckets.at(key).at("effects");
    CHECK(std::any_of(entries.begin(), entries.end(), [start](const auto& e) {
        return e.at("effectId") == kEffect && e.at("sourceId") == kEffect &&
               e.at("registeredRound") == start && e.at("duration") == kRounds &&
               e.at("isExpired") == false && e.at("invalidated") == false;
    }), "fullstate shows the live 52 window and original start");
}

struct Probe {
    std::size_t begin;
    int owner_hp;
    int foe_pp;
    int foe_speed;

    Probe(const BattleContext& ctx, int foe_slot)
        : begin(ctx.tape_.samples().size()), owner_hp(pet(ctx, kOwner).hp()),
          foe_pp(pet(ctx, kFoe).skills[foe_slot].pp), foe_speed(ctx.ability_levels[kFoe][kSpeed]) {}
};

void check_probe(const BattleContext& ctx, Probe before, int foe_slot, bool blocked) {
    const bool attribute = foe_slot == 1;
    int used = 0, hit = 0, invalid = 0, blocked_events = 0, red = 0, red_hits = 0;
    for (std::size_t i = before.begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.target == kFoe) {
                CHECK(e.actor == kOwner && e.amount == kEffect && e.grant_id > 0 && e.blocked,
                      "the 52-generated real rule, not a miss, blocked the foe's move");
                ++blocked_events;
            } else if (e.actor == kFoe && e.target == kOwner) {
                switch (e.type) {
                    case EventType::EVENT_SKILL_USED:
                        CHECK(e.skill_id == (attribute ? kAgility : kAttack) && e.used_attribute == attribute,
                              "the intended original DB probe was attempted");
                        ++used;
                        break;
                    case EventType::EVENT_HIT: ++hit; break;
                    case EventType::EVENT_SKILL_INVALID: ++invalid; break;
                    case EventType::EVENT_TAKE_DAMAGE:
                        CHECK_EQ(e.damage_kind, static_cast<int>(DamageKind::NORMAL), "the open attack lands ordinary red damage");
                        red += e.amount;
                        ++red_hits;
                        break;
                    default: break;
                }
            }
        }
    }
    CHECK_EQ(used, 1, "one real foe skill attempt");
    CHECK_EQ(hit, blocked ? 0 : 1, "52 removes the hit itself, unlike HIT_INVALID");
    CHECK_EQ(invalid, blocked ? 1 : 0, "52 enters the actual skill-invalid route");
    CHECK_EQ(blocked_events, blocked ? 1 : 0, "one matching real seal response only when the first-mover tick runs");
    CHECK_EQ(red_hits, !blocked && !attribute ? 1 : 0, "the unsealed attack alone deals red damage");
    CHECK_EQ(red > 0, !blocked && !attribute, "damage proves whether the real attack landed");
    CHECK_EQ(pet(ctx, kOwner).hp(), before.owner_hp - red, "owner HP agrees with actual red damage");
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], before.foe_speed + (attribute && !blocked ? 2 : 0),
             "the real attribute effect can apply only on an unsealed hit");
    CHECK_EQ(pet(ctx, kFoe).skills[foe_slot].pp, before.foe_pp - 1, "the genuinely attempted probe spent PP");
    CHECK(std::none_of(ctx.rule_center_.entries().begin(), ctx.rule_center_.entries().end(),
                       [](const auto& ticket) { return ticket.source_effect_id == kEffect; }),
          "the transient round seal was consumed by time, not retained at the decision");
}

EffectFn cast_window(Source& source, bool early) {
    auto& ctx = source.context();
    const auto cast = check_carrier(pet(ctx, kOwner).skills[0]);
    const auto& quick = pet(ctx, kOwner).skills[1];
    CHECK(quick.id == kQuick && quick.must_hit && quick.priority == 1 && quick.effectBranches().empty(),
          "the real priority attack can reverse the speed order without auxiliary effects");
    check_native(pet(ctx, kOwner).skills[2], 4, {0, 100, 2});
    check_native(pet(ctx, kFoe).skills[1], 4, {kSpeed, 100, 2});
    const int round = ctx.roundCount;
    const Probe before(ctx, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the initial cast completed before the fork");
    CHECK(ctx.ws.preemptive_right == (early ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
          "the real cast followed its intended action order");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, 0, "20498 used its one original PP");
    check_probe(ctx, before, 0, false);
    check_tick(ctx, round + (early ? 0 : 1), cast);
    return cast;
}

void test_window(bool early) {
    Source mother(fixture(early), kSeed);
    Source direct(fixture(early), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount + (early ? 0 : 1);
    const int expiry = start + kRounds;
    const auto cast = cast_window(mother, early);
    CHECK(cast_window(direct, early) == cast, "independent same-seed FSM ran the same cast");
    const Checkpoint parked(root);
    check_display(parked, start);
    parked.matches(direct.context(), "independent play reached the same live 52 decision");

    // MUT: skip BattleCloneFieldOrdinal::skills_effects only on this fork.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, cast);
    parked.matches(replay, "fork inherited the live first-mover window");

    auto sibling = mother.clone();
    const auto& divergent = sibling->context();
    if (early) {
        submit(*sibling, kOwner, Action::ChoosePet, 1);
        submit(*sibling, kFoe, Action::Skip);
        fresh_decision(divergent);
        CHECK_EQ(divergent.on_stage[kOwner], 1, "only the divergent branch switched");
        CHECK(!find_tick(divergent, false), "the switched branch alone lost its on-stage tick");
    } else {
        const Probe before(divergent, 0);
        submit(*sibling, kOwner, Action::SelectSkill, 3); // Equal priority: faster foe goes first.
        submit(*sibling, kFoe, Action::SelectSkill);
        fresh_decision(divergent);
        CHECK(divergent.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2, "the sibling owner acted second while the window was live");
        check_probe(divergent, before, 0, false);
        check_tick(divergent, start, cast); // The gate did not destroy the duration.
    }
    parked.matches(root, "the divergent action left the mother unchanged");
    parked.matches(replay, "the divergent action left the replay fork unchanged");
    const Checkpoint sibling_parked(divergent);

    const auto both = [&](int side, int slot) {
        const Checkpoint before(direct.context());
        submit(*fork, side, Action::SelectSkill, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not advance the mother");
        sibling_parked.matches(divergent, "the divergent sibling remained isolated");
        submit(direct, side, Action::SelectSkill, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed independent FSM agrees after each input");
    };
    const auto follow = [&](int owner_slot, int foe_slot, bool blocked) {
        const int round = replay.roundCount;
        const Probe before(replay, foe_slot);
        both(kOwner, owner_slot);
        both(kFoe, foe_slot);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, round + 1, "one genuine round completed in both FSMs");
        CHECK(replay.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "the replay owner actually acted first");
        check_probe(replay, before, foe_slot, blocked);
    };
    if (early) {
        follow(2, 0, true); // Current implementation also seals on a first-moving attribute skill.
    } else {
        follow(1, 1, true); // First-moving attack seals the foe's real attribute skill.
        check_tick(replay, start, cast);
        follow(1, 0, true); // It also seals the foe's real attack on the second live round.
    }
    CHECK_EQ(replay.roundCount, expiry, "both opening orders reached their original expiry");
    CHECK(!find_tick(replay, true), "52 is no longer active at the expiry boundary");
    follow(1, 0, false);
    CHECK(!find_tick(replay, false), "the expired tick is physically gone after cleanup");
    check_tick(root, start, cast);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window(true);
    test_window(false);
}
