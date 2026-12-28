// Effect 781: DB move 17665, sole [781:2]. Use 28469's audited, breakable
// 843 priority window (as in scenario_99019), then break it with 17665.
// The production grant is one SEAL_ATTRIBUTE_HIT round ticket, not an
// attempt charge: duration takes precedence over the count=1 API argument.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 17665;
constexpr int kEffect = 781;
constexpr int kRounds = 2;
constexpr int kWindow = 28469;
constexpr int kWindowEffect = 843;
constexpr int kPriority = 2;
constexpr int kAgility = 20017;
constexpr int kAttack = 10037;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr unsigned kSeed = 1234u;
constexpr auto kKind = SealKind::SEAL_ATTRIBUTE_HIT;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack},
                                          200, 100, 3000);
    const auto foe = scenario::make_pet(2, "audit foe", {kWindow, kAgility, kAttack, kAttack, kAttack},
                                        120, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Physical && skill.power == 80 && !skill.must_hit &&
              skill.accuracy == 100 && skill.priority == 3 && skill.maxPP == 15 && skill.carryEffects.empty(),
          "use the full unmodified DB carrier, including its natural +3 priority");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is registered at selection");
    const auto& effect = check_native(skill, kEffect, {kRounds});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "781 is the sole native HIT clause");
}

bool live_window(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kFoe);
    return std::any_of(bucket.begin(), bucket.end(), [&](const auto& entry) {
        const auto& node = entry.second;
        return node.getEffectId() == kWindowEffect && node.isRoundEffect() && !node.isActionOneShot() &&
               node.source_id_ == kWindowEffect && node.valid_id_ == ctx.round_effect_valid_id[kFoe] &&
               !node.isExpired(ctx.roundCount) && EffectFactory::is_clone_audited(*node.getEffect());
    });
}

int check_ticket(const BattleContext& ctx, int remaining) {
    int count = 0, grant = 0;
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id != kEffect) continue;
        ++count;
        CHECK(ticket.category == RuleCategory::SEAL && ticket.subtype == static_cast<int>(kKind) &&
                  ticket.source_owner == kOwner && ticket.source_slot == -1 && ticket.target == kFoe &&
                  ticket.scope == EffectScope::ON_STAGE && ticket.source_valid_id == ctx.round_effect_valid_id[kOwner],
              "781 grants a caster-owned attribute HIT_INVALID seal, not an ordinary skill-invalid seal");
        CHECK(ticket.is_round_type() && ticket.remaining_counts == 0 && ticket.remaining_rounds == remaining &&
                  ticket.penetrable && !ticket.consumed_when_pierced && !ticket.condition && ticket.source_id > 0,
              "the single unconditional round ticket retains its real duration and handle");
        grant = ticket.source_id;
    }
    // SEAL uses tick-and-erase, not the absolute register_round predicate.
    CHECK_EQ(count, remaining > 0 ? 1 : 0, "expected exactly one live 781 ticket in rule_center_ while the window is active");
    return grant;
}

void check_display(const Checkpoint& snapshot, int grant) {
    const auto& tickets = snapshot.state.at("ruleTickets");
    CHECK(std::any_of(tickets.begin(), tickets.end(), [&](const auto& entry) {
        return entry.at("sourceEffectId") == kEffect && entry.at("grantId") == grant &&
               entry.at("category") == static_cast<int>(RuleCategory::SEAL) &&
               entry.at("subtype") == static_cast<int>(kKind) && entry.at("target") == kFoe &&
               entry.at("rounds") == kRounds - 1 && entry.at("counts") == 0;
    }), "fullstate shows the one 781 round ticket, its subtype and remaining round");
}

int breaks(const BattleContext& ctx, std::size_t begin) {
    return count_events(ctx, begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_BREAK && event.actor == kOwner && event.target == kFoe;
    });
}

enum class Probe { SealedAttribute, OpenAttribute, Attack };

void check_probe(const BattleContext& ctx, std::size_t begin, Probe probe, int grant = 0) {
    const bool sealed = probe == Probe::SealedAttribute;
    const bool open = probe == Probe::OpenAttribute;
    const bool attack = probe == Probe::Attack;
    int used = 0, hit = 0, invalid = 0, resolved = 0, boosts = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && event.target == kFoe) {
                CHECK(event.actor == kOwner && event.amount == kEffect && event.grant_id == grant && event.blocked,
                      "the same single 781 ticket resolved the matching attribute attempt");
                ++resolved;
            } else if (event.type == EventType::EVENT_STAT_CHANGED && event.target == kFoe) {
                CHECK(event.stat_index == kSpeed && event.level_delta == 2, "only released Agility raises the foe's speed");
                ++boosts;
            } else if (event.actor == kFoe && event.target == kOwner) {
                switch (event.type) {
                    case EventType::EVENT_SKILL_USED:
                        CHECK(event.skill_id == (attack ? kAttack : kAgility) && event.used_attribute == !attack,
                              "the real probe was used in its native category");
                        ++used;
                        break;
                    case EventType::EVENT_HIT: ++hit; break;
                    case EventType::EVENT_SKILL_INVALID: ++invalid; break;
                    default: break;
                }
            }
        }
    }
    CHECK_EQ(used, 1, "one real skill attempt");
    CHECK_EQ(hit, 1, "the probe still hits even when its attribute effect is sealed");
    CHECK_EQ(invalid, 0, "781 never enters SKILL_INVALID or its compensation route");
    CHECK(ctx.ws.skill_exec_result[kFoe] == SkillExecResult::HIT, "the normal HIT result is retained");
    CHECK_EQ(resolved, sealed ? 1 : 0, "the one seal responds once to a matching use, not to attacks or after expiry");
    CHECK_EQ(boosts, open ? 1 : 0, "only unsealed Agility applied its hit effect");
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], open ? 2 : 0, "observed stages distinguish hit suppression from an open hit");
}

int break_and_seal(Source& source) {
    auto& ctx = source.context();
    check_carrier(pet(ctx, kOwner).skills[0]);
    check_native(pet(ctx, kFoe).skills[0], kWindowEffect, {4, kPriority});
    check_native(pet(ctx, kFoe).skills[1], 4, {kSpeed, 100, 2});
    CHECK_EQ(check_ticket(ctx, 0), 0, "no 781 ticket before the real break");
    const int foil_pp = pet(ctx, kFoe).skills[0].pp;
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, foil_pp - 1, "28469 was really used");
    CHECK(live_window(ctx), "the actual audited 843 window is active and breakable before the attack");

    const int epoch = ctx.round_effect_valid_id[kFoe];
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const int foe_hp = pet(ctx, kFoe).hp();
    const auto begin = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "17665 hit before the foe's Agility");
    CHECK_EQ(ctx.ws.preemptive_level[kFoe], kPriority, "the real 843 was active during move-order calculation");
    CHECK_EQ(breaks(ctx, begin), 1, "the real attack successfully broke the live 843 window once");
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch + 1, "the foe's round epoch advanced once");
    CHECK(!live_window(ctx), "the 843 node lost its live window");
    CHECK(pet(ctx, kFoe).hp() < foe_hp, "the original 17665 also landed ordinary red damage");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "17665 spent its own PP");
    const int grant = check_ticket(ctx, kRounds - 1);
    check_probe(ctx, begin, Probe::SealedAttribute, grant);
    return grant;
}

void test_break_attribute_hit() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const int grant = break_and_seal(mother);
    CHECK_EQ(break_and_seal(direct), grant, "same-seed direct play broke and granted the identical ticket");
    const auto& root = mother.context();
    const int epoch = root.round_effect_valid_id[kFoe];
    const Checkpoint parked(root);
    check_display(parked, grant);
    parked.matches(direct.context(), "independent FSM reached the same post-break seal decision");

    // MUT: skip BattleCloneFieldOrdinal::rule_center_ on this materialization.
    // The live-ticket count in check_ticket fails before comparison or input.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(check_ticket(replay, kRounds - 1), grant, "fork retained the same live 781 ticket and handle");
    parked.matches(replay, "the post-break fork kept the single remaining round");

    auto sibling = mother.clone();
    const auto& bypass = sibling->context();
    const auto sibling_begin = bypass.tape_.samples().size();
    const int sibling_hp = pet(bypass, kOwner).hp();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill, 2);
    fresh_decision(bypass);
    check_probe(bypass, sibling_begin, Probe::Attack);
    CHECK(pet(bypass, kOwner).hp() < sibling_hp, "the sibling's attack dealt damage despite the live pre-round seal");
    CHECK_EQ(check_ticket(bypass, 0), 0, "the ticket aged out even without a matching use");
    parked.matches(root, "the sibling's expiry did not delete the mother's ticket");
    parked.matches(replay, "the sibling's expiry did not delete the replay ticket");
    const Checkpoint sibling_parked(bypass);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance independent play");
        parked.matches(root, "fork input did not change the parked mother");
        CHECK_EQ(check_ticket(root, kRounds - 1), grant, "consuming the remaining round in the fork did not age the mother's ticket");
        sibling_parked.matches(bypass, "fork input did not advance the attack sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed independent FSM agrees after each input");
        CHECK_EQ(replay.round_effect_valid_id[kFoe], epoch, "no subsequent attack rewrote the broken foe epoch");
    };
    const int start = replay.roundCount;
    for (int round = 0; round < 2; ++round) {
        const auto begin = replay.tape_.samples().size();
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, start + round + 1, "two full replay rounds through expiry");
        check_probe(replay, begin, round == 0 ? Probe::SealedAttribute : Probe::OpenAttribute, grant);
        CHECK_EQ(check_ticket(replay, 0), 0, "the original ticket is gone once its remaining round was spent");
        CHECK_EQ(breaks(replay, begin), 0, "a seal response never issues another break");
    }
    const auto begin = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK_EQ(breaks(replay, begin), 0, "using 17665 without a real window cannot break or regrant");
    CHECK_EQ(check_ticket(replay, 0), 0, "no 781 ticket was granted on the no-window path");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_break_attribute_hit();
}
