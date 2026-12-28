// Effect 478: real DB move 21893 carries only [478] with args [2].
// round_window.cpp grants a caster-owned, on-stage RuleCenter seal on the
// opponent: ordinary attribute skill invalidation, not attack or HIT_INVALID.
// The first cast round consumes one turn; fork with the last turn still live.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kMove = 21893;
constexpr int kEffect = 478;
constexpr int kRounds = 2;
constexpr int kAgility = 20017;
constexpr int kAttack = 10037;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr unsigned kSeed = 1234u;
constexpr auto kKind = SealKind::SEAL_ATTRIBUTE;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack},
                                           200, 100, 3000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kAgility, kAttack, kAttack, kAttack, kAttack},
                                        120, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.must_hit &&
              skill.power == 0 && skill.priority == 0 && skill.maxPP == 5,
          "use the unmodified 21893 attribute carrier");
    (void)check_native(skill, kEffect, {kRounds});
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "only base priority accompanies the original 478 branch");
    for (const auto& [result, nodes] : skill.effectBranches()) {
        CHECK(result == SkillExecResult::HIT || nodes.empty(), "21893 has no additional effect branch");
    }
}

int check_ticket(const BattleContext& ctx, int remaining) {
    const auto& rules = ctx.rule_center_;
    int count = 0, grant = 0;
    for (const RuleTicket& ticket : rules.entries()) {
        if (ticket.source_effect_id != kEffect) continue;
        ++count;
        CHECK(ticket.category == RuleCategory::SEAL && ticket.subtype == static_cast<int>(kKind) &&
                  ticket.source_owner == kCaster && ticket.source_slot == -1 && ticket.target == kFoe &&
                  ticket.scope == EffectScope::ON_STAGE && ticket.source_valid_id == ctx.round_effect_valid_id[kCaster],
              "478 is a caster-owned on-stage attribute seal with its original binding epoch");
        CHECK(ticket.is_round_type() && ticket.remaining_counts == 0 && ticket.remaining_rounds == remaining &&
                  ticket.penetrable && !ticket.consumed_when_pierced && !ticket.condition,
              "478 is an unconditional round ticket, not a per-use or hit-invalid ticket");
        CHECK(ticket.source_id > 0, "the real rule grant has a live handle");
        grant = ticket.source_id;
    }
    // SEAL is tick-and-erase, not an absolute register_round window. The
    // runtime notify path uses the ticket's presence, not is_expired().
    CHECK_EQ(count, remaining > 0 ? 1 : 0, "expected the live 478 ticket in rule_center_, or no ticket after expiry");
    return grant;
}

void check_display(const Checkpoint& snapshot, int grant) {
    const auto& tickets = snapshot.state.at("ruleTickets");
    CHECK(std::any_of(tickets.begin(), tickets.end(), [&](const auto& entry) {
        return entry.at("sourceEffectId") == kEffect && entry.at("grantId") == grant &&
               entry.at("category") == static_cast<int>(RuleCategory::SEAL) &&
               entry.at("subtype") == static_cast<int>(kKind) && entry.at("target") == kFoe &&
               entry.at("rounds") == kRounds - 1 && entry.at("counts") == 0;
    }), "fullstate shows the 478 rule, its kind, target, grant and remaining duration");
}

int hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].hp();
}

struct BeforeRound {
    std::size_t begin;
    int caster_hp;
    int foe_speed_level;

    explicit BeforeRound(const BattleContext& ctx)
        : begin(ctx.tape_.samples().size()), caster_hp(hp(ctx, kCaster)),
          foe_speed_level(ctx.ability_levels[kFoe][kSpeed]) {}
};

enum class Probe { BlockedAttribute, Attack, OpenAttribute };

void check_probe(const BattleContext& ctx, BeforeRound before, Probe probe, int grant = 0) {
    const bool blocked = probe == Probe::BlockedAttribute;
    const bool attack = probe == Probe::Attack;
    const bool boosted = probe == Probe::OpenAttribute;
    int used = 0, invalid = 0, hit = 0, seal_resolved = 0, speed_changes = 0, red_hits = 0, red = 0;
    for (std::size_t i = before.begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && event.target == kFoe) {
                CHECK(event.actor == kCaster && event.amount == kEffect && event.grant_id == grant && event.blocked,
                      "the 478 ticket's original handle caused the actual block");
                ++seal_resolved;
            } else if (event.type == EventType::EVENT_STAT_CHANGED && event.target == kFoe && event.stat_index == kSpeed) {
                CHECK_EQ(event.level_delta, 2, "the released Agility's real effect raised speed by two");
                ++speed_changes;
            } else if (event.actor == kFoe && event.target == kCaster) {
                switch (event.type) {
                    case EventType::EVENT_SKILL_USED:
                        CHECK_EQ(event.skill_id, attack ? kAttack : kAgility, "the intended real probe was used");
                        CHECK_EQ(event.used_attribute, !attack, "the probe has the intended skill category");
                        ++used;
                        break;
                    case EventType::EVENT_SKILL_INVALID: ++invalid; break;
                    case EventType::EVENT_HIT: ++hit; break;
                    case EventType::EVENT_TAKE_DAMAGE:
                        CHECK_EQ(event.damage_kind, static_cast<int>(DamageKind::NORMAL), "the unsealed attack deals red damage");
                        red += event.amount;
                        ++red_hits;
                        break;
                    default: break;
                }
            }
        }
    }
    CHECK_EQ(used, 1, "the target actually attempted the selected skill");
    CHECK_EQ(invalid, blocked ? 1 : 0, "ordinary attribute seal invalidates the skill, not just its hit effect");
    CHECK_EQ(hit, blocked ? 0 : 1, "a blocked attribute skill does not hit; allowed probes do");
    CHECK_EQ(seal_resolved, blocked ? 1 : 0, "478 responds once to an attribute attempt and never to an attack or after expiry");
    CHECK_EQ(speed_changes, boosted ? 1 : 0, "only Agility after expiry applies its effect");
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], before.foe_speed_level + (boosted ? 2 : 0), "speed matches the real outcome");
    CHECK_EQ(red_hits, attack ? 1 : 0, "only the allowed attack lands red damage");
    CHECK_EQ(red > 0, attack, "the attack must land even while 478 is active");
    CHECK_EQ(hp(ctx, kCaster), before.caster_hp - red, "the actual HP loss equals recorded red damage");
}

int cast_window(Source& source) {
    auto& ctx = source.context();
    check_carrier(ctx.getPet(kCaster).skills[0]);
    check_native(ctx.getPet(kFoe).skills[0], 4, {kSpeed, 100, 2});
    const BeforeRound before(ctx);
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    const int round = ctx.roundCount;
    submit(source, kCaster, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "the real cast grants 478 before the opening probe");
    CHECK_EQ(ctx.roundCount, round + 1, "the cast round has already ticked once");
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 1, "the full carrier spent one PP");
    const int grant = check_ticket(ctx, kRounds - 1);
    check_probe(ctx, before, Probe::BlockedAttribute, grant);
    return grant;
}

void test_window(Probe live_probe) {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const int grant = cast_window(mother);
    CHECK_EQ(cast_window(direct), grant, "the independent same-seed cast has the same ticket handle");
    const Checkpoint parked(root);
    check_display(parked, grant);
    parked.matches(direct.context(), "direct play reached the live seal decision");

    // MUT: skip BattleCloneFieldOrdinal::rule_center_ on this materialization
    // only. check_ticket must fail before the generic checkpoint comparison.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(check_ticket(replay, kRounds - 1), grant, "fork retained the live 478 ticket and its handle");
    parked.matches(replay, "post-cast fork inherited the live seal");

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(root, "fork input, damage and expiry did not change the mother");
        CHECK_EQ(check_ticket(root, kRounds - 1), grant, "branch resolution did not consume or age the mother's ticket");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same seed and inputs through the cloned seal");
    };
    const auto probe_round = [&](Probe probe) {
        const int round = replay.roundCount;
        const BeforeRound before(replay);
        both(kCaster, Action::Skip);
        both(kFoe, Action::SelectSkill, probe == Probe::Attack ? 1 : 0);
        fresh_decision(replay);
        CHECK_EQ(replay.roundCount, round + 1, "an actual replay round completed");
        check_probe(replay, before, probe, grant);
    };

    probe_round(live_probe);
    CHECK_EQ(replay.roundCount, start + kRounds, "the original two-round window is over");
    (void)check_ticket(replay, 0);
    probe_round(Probe::OpenAttribute);
    (void)check_ticket(replay, 0);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window(Probe::BlockedAttribute);
    test_window(Probe::Attack);
}
