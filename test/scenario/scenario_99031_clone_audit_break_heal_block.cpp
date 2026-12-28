// Effect 797: SQLite attack 18171 has only [797:2]. Scenario_072 B1 establishes
// the SUCCESS gate. Here actual 20500 [58:2] opens the breakable window, and
// actual 20309 [43:3] probes both blocked rounds and the first unblocked round.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 797;
constexpr int kBreak = 18171;
constexpr int kWindow = 20500;
constexpr int kHeal = 20309;
constexpr int kBasic = 10037;
constexpr int kBlockRounds = 2;
constexpr int kMaxHp = 1200;
constexpr int kHealAmount = kMaxHp / 3;
constexpr unsigned int kSeed = 1234u;
constexpr int kHealBlock = static_cast<int>(ImmunityType::HEAL_BLOCK);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster",
        {kBreak, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMaxHp);
    auto foe = scenario::make_pet(2, "audit opponent",
        {kWindow, kHeal, kBasic, kBasic, kBasic}, 100, 90, kMaxHp);
    auto reserve = scenario::make_pet(3, "audit reserve",
        {kBasic, kHeal, kBasic, kBasic, kBasic}, 90, 80, kMaxHp);
    foe.hp() = reserve.hp() = 500;  // Enough deficit that a normal 20309 heals its full fraction.
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

bool live_window(const BattleContext& ctx) {
    const auto& nodes = ctx.skills_effects.at(State::BATTLE_ROUND_START, kFoe);
    return std::ranges::any_of(nodes, [&](const auto& entry) {
        const auto& node = entry.second;
        return node.getEffectId() == 58 && node.isRoundEffect() && !node.isActionOneShot() &&
               !node.isExpired(ctx.roundCount) && node.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

const RuleTicket* live_block(const BattleContext& ctx) {
    const RuleTicket* found = nullptr;
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.category != RuleCategory::IMMUNE || ticket.subtype != kHealBlock ||
            ticket.source_effect_id != kEffect || ctx.rule_center_.is_expired(ticket, ctx.roundCount)) continue;
        CHECK(!found, "797 produced exactly one live heal-block ticket, not duplicates");
        found = &ticket;
    }
    return found;
}

void check_no_block(const BattleContext& ctx) {
    CHECK(!live_block(ctx) && !ctx.is_immune(kFoe, ImmunityType::HEAL_BLOCK, State::BATTLE_SECOND_SKILL_EFFECT),
          "no live 797 ticket can suppress the target's skill healing");
}

void check_block(const BattleContext& ctx, const RuleTicket& ticket, int cast_round) {
    CHECK(ticket.source_owner == kFoe && ticket.target == kFoe && ticket.scope == EffectScope::ON_STAGE &&
              ticket.source_effect_id == kEffect && ticket.immunity_alias == kEffect && ticket.source_id > 0 &&
              ticket.coverage == coverage_all() && ticket.remaining_counts == 0 && !ticket.soul &&
              !ticket.anomaly_condition && !ticket.anomaly_roll && ticket.source_valid_id == 0,
          "797 installs a pure-data, target-bound heal-block window");
    CHECK(ticket.register_round == cast_round && ticket.remaining_rounds == kBlockRounds &&
              ctx.is_immune(kFoe, ImmunityType::HEAL_BLOCK, State::BATTLE_SECOND_SKILL_EFFECT) &&
              !ctx.is_immune(kOwner, ImmunityType::HEAL_BLOCK, State::BATTLE_FIRST_SKILL_EFFECT),
          "797 covers the target's action from the cast round for exactly two rounds");
}

int skill_uses(const BattleContext& ctx, std::size_t begin, int side, int id) {
    return count_events(ctx, begin, [=](const BattleEvent& event) {
        return event.type == EventType::EVENT_SKILL_USED && event.actor == side && event.skill_id == id;
    });
}

void check_heal(const BattleContext& ctx, std::size_t begin, int pp_before, int hp_without_heal, int amount) {
    CHECK_EQ(skill_uses(ctx, begin, kFoe, kHeal), 1, "the foe actually attempted 20309");
    CHECK_EQ(ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].skills[1].pp, pp_before - 1, "20309 spent PP whether blocked or not");
    CHECK_EQ(ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp(), hp_without_heal + amount, "20309 changed HP only by the allowed restoration");
    CHECK_EQ(ctx.ws.last_heal_amount[kFoe], amount, "healing ledger records actual restoration");
    const int events = count_events(ctx, begin, [&](const BattleEvent& event) {
        if (event.type != EventType::EVENT_HEAL_RESTORED) return false;
        CHECK(event.actor == -1 && event.target == kFoe && event.amount == amount,
              "the healing event identifies the right target and actual amount");
        return true;
    });
    CHECK_EQ(events, amount > 0 ? 1 : 0, "blocked healing must not emit a restoration event");
}

void prepare(Source& source, bool open_window) {
    auto& ctx = source.context();
    const auto& skill = ctx.getPet(kOwner).skills[0];
    check_native(skill, kEffect, {kBlockRounds});
    CHECK(skill.id == kBreak && skill.type == SkillType::Physical && skill.power == 80 &&
              skill.accuracy == 100 && !skill.must_hit && skill.effectBranches().size() == 1 &&
              skill.carryEffects.empty(), "use the whole original 18171 attack");
    check_native(ctx.getPet(kFoe).skills[0], 58, {2});
    check_native(ctx.getPet(kFoe).skills[1], 43, {3});
    const auto begin = ctx.tape_.samples().size();
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, open_window ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(skill_uses(ctx, begin, kFoe, kWindow), open_window ? 1 : 0, "20500 establishes the real setup window");
    CHECK(live_window(ctx) == open_window && ctx.has_round_effects(kFoe) == open_window &&
              !ctx.rule_center_.has_round_type(kFoe), "the only breakable prerequisite is the original 58 window");
    check_no_block(ctx);
}

int cast_break(Source& source, bool success, bool window_survives = false) {
    auto& ctx = source.context();
    const int round = ctx.roundCount;
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int heal_pp = ctx.getPet(kFoe).skills[1].pp;
    const int hp = ctx.getPet(kFoe).hp();
    const auto begin = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the break and heal attempts completed one round");
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "18171 actually acts before the heal attempt");
    CHECK_EQ(skill_uses(ctx, begin, kOwner, kBreak), 1, "the original 18171 was executed");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "18171 spent PP on both gate outcomes");
    int breaks = 0;
    int red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type == EventType::EVENT_BREAK) {
                CHECK(event.actor == kOwner && event.target == kFoe && red == 0,
                      "the caster really broke the foe's window before red damage");
                ++breaks;
            }
            if (event.type == EventType::EVENT_TAKE_DAMAGE && event.actor == kOwner && event.target == kFoe &&
                event.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += event.amount;
        }
    }
    CHECK_EQ(breaks, success ? 1 : 0, "only a successful break emits EVENT_BREAK");
    CHECK(red > 0 && red < hp, "the real attack dealt nonlethal damage in every control");
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch + (success ? 1 : 0), "the epoch advances only on a real break");
    CHECK(live_window(ctx) == window_survives, "only an immune, unbroken 58 remains live");
    check_heal(ctx, begin, heal_pp, hp - red, success ? 0 : kHealAmount);
    if (success) {
        const auto* ticket = live_block(ctx);
        CHECK(ticket, "a successful break granted a live 797 ticket");
        check_block(ctx, *ticket, round);
    } else {
        check_no_block(ctx);
    }
    return round;
}

void test_replay() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    prepare(mother, true);
    prepare(direct, true);
    const int round = cast_break(mother, true);
    CHECK_EQ(cast_break(direct, true), round, "independent same-seed FSM reached the successful break decision");
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "same-seed post-break decisions agree");
    auto fork = mother.clone();
    auto& replay = fork->context();
    const auto* ticket = live_block(replay);
    CHECK(ticket, "797 clone materialized the HEAL_BLOCK ticket in rule_center_");
    check_block(replay, *ticket, round);
    CHECK_EQ(ticket->source_id, live_block(ctx)->source_id, "the cloned ticket kept its original handle");
    parked.matches(replay, "the fork starts with the same live ticket and event tape");
    const auto visible = nlohmann::json::parse(replay.getFullStateJson()).at("ruleTickets");
    CHECK(std::ranges::any_of(visible, [&](const auto& entry) {
        return entry.at("sourceEffectId") == kEffect && entry.at("subtype") == kHealBlock &&
               entry.at("target") == kFoe && entry.at("grantId") == ticket->source_id && entry.at("expired") == false;
    }), "fullstate exposes the clone's live 797 heal-block ticket");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kFoe], 1, "the divergent branch replaced the affected pet");
    check_no_block(switched);
    parked.matches(ctx, "the sibling's switch did not clear the mother's ticket");
    parked.matches(replay, "the sibling's switch did not clear the replay ticket");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "branch input did not advance the independent battle");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "797 replay agrees with direct play after each input");
        parked.matches(ctx, "replay left the source at the post-break decision");
        sibling_parked.matches(switched, "replay left the switched branch independent");
    };
    for (int offset = 1; offset <= kBlockRounds; ++offset) {
        CHECK_EQ(replay.roundCount, round + offset, "follow the original two-round timer boundary");
        const bool blocked = offset < kBlockRounds;
        if (blocked) {
            const auto* active = live_block(replay);
            CHECK(active, "the remaining post-clone round still has the original ticket");
            check_block(replay, *active, round);
        } else {
            check_no_block(replay);
        }
        const auto begin = replay.tape_.samples().size();
        const int hp = replay.getPet(kFoe).hp();
        const int pp = replay.getPet(kFoe).skills[1].pp;
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        fresh_decision(direct.context());
        check_heal(replay, begin, pp, hp, blocked ? 0 : kHealAmount);
    }
    CHECK_EQ(replay.roundCount, round + kBlockRounds + 1, "two replayed rounds crossed natural expiration");
    check_no_block(replay);
    CHECK(live_block(ctx), "neither switch nor expiry in another branch touched the parked ticket");
}

void test_negative_gates() {
    Source empty(fixture(), kSeed);
    prepare(empty, false);
    cast_break(empty, false);

    Source warded(fixture(), kSeed);
    prepare(warded, true);
    CHECK(warded.context().grant_immunity(kFoe, ImmunityType::BREAK, coverage_all(), 0, 1) > 0,
          "a data-only break ward protects the real 58 window for the attempted cast");
    cast_break(warded, false, true);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_replay();
    test_negative_gates();
}
