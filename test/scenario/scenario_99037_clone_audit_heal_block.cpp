// Effect 679: real DB move 27621 [679:2], 95% accuracy (not sure-hit).
// round_window.cpp installs an on-stage HEAL_BLOCK ticket on the target.
// Wound it with an actual attack, then use 20309 [43:3] during the casting
// round, the remaining cloned round, and the first round after expiry.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 679;
constexpr int kMove = 27621;
constexpr int kHeal = 20309;
constexpr int kAttack = 10037;
constexpr int kRounds = 2;
constexpr int kAccuracy = 95;
constexpr int kMaxHp = 1500;
constexpr int kHealAmount = kMaxHp / 3;
constexpr int kSubtype = static_cast<int>(ImmunityType::HEAL_BLOCK);
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack},
                                           200, 1200, kMaxHp);
    const auto target = scenario::make_pet(2, "audit target", {kHeal, kAttack, kAttack, kAttack, kAttack},
                                           100, 80, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kHeal, kAttack, kAttack, kAttack, kAttack},
                                            90, 80, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({target, reserve, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

const RuleTicket* live_block(const BattleContext& ctx) {
    const RuleTicket* found = nullptr;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.category != RuleCategory::IMMUNE || t.subtype != kSubtype || t.source_effect_id != kEffect ||
            ctx.rule_center_.is_expired(t, ctx.roundCount)) continue;
        CHECK(!found, "only one live 679 heal-block ticket exists");
        found = &t;
    }
    return found;
}

void check_ticket(const BattleContext& ctx, const RuleTicket& t, int start) {
    CHECK(t.source_owner == kFoe && t.target == kFoe && t.source_slot == -1 && t.scope == EffectScope::ON_STAGE &&
              t.coverage == coverage_all() && t.immunity_alias == kEffect && t.source_id > 0 &&
              t.source_valid_id == 0 && t.remaining_counts == 0 && !t.soul && !t.anomaly_condition && !t.anomaly_roll,
          "679 really creates the target-bound data-only ticket, not a caster-bound effect");
    CHECK_EQ(t.register_round, start, "the original cast round is the ticket start");
    CHECK_EQ(t.remaining_rounds, kRounds, "the original duration remains two rounds");
    CHECK(ctx.is_immune(kFoe, ImmunityType::HEAL_BLOCK, State::BATTLE_SECOND_SKILL_EFFECT) &&
              !ctx.is_immune(kOwner, ImmunityType::HEAL_BLOCK, State::BATTLE_FIRST_SKILL_EFFECT),
          "heal_impl can observe the block on the target but not on the caster");
}

void check_clear(const BattleContext& ctx) {
    CHECK(!live_block(ctx) && !ctx.is_immune(kFoe, ImmunityType::HEAL_BLOCK, State::BATTLE_SECOND_SKILL_EFFECT),
          "no live block remains at the target's healing timing");
}

void check_heal(const BattleContext& ctx, std::size_t from, int hp_before, int pp_before, int amount) {
    CHECK(hp_before > 0 && kMaxHp - hp_before >= kHealAmount, "the genuinely wounded target can receive a full fraction");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == kHeal;
    }), 1, "the target really used 20309");
    CHECK_EQ(active(ctx, kFoe).skills[0].pp, pp_before - 1, "20309 spent PP even when its healing was blocked");
    CHECK_EQ(active(ctx, kFoe).hp(), hp_before + amount, "the target HP reflects only the allowed amount");
    CHECK_EQ(ctx.ws.last_heal_amount[kFoe], amount, "the actual heal ledger matches the target HP gain");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_HEAL_RESTORED) return false;
        CHECK(e.target == kFoe && e.amount == amount, "the heal event reports the target's actual restoration");
        return true;
    }), amount > 0 ? 1 : 0, "blocking the heal suppresses its restoration event");
}

int cast_block(Source& battle) {
    auto& ctx = battle.context();
    const auto& skill = ctx.getPet(kOwner).skills[0];
    check_native(skill, kEffect, {kRounds});
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 && skill.accuracy == kAccuracy &&
              !skill.must_hit && skill.priority == 0 && skill.maxPP == 10 && skill.carryEffects.empty() &&
              skill.effectBranches().size() == 1 &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "use the full unchanged, non-sure-hit DB carrier");
    CHECK_EQ(ctx.getPet(kFoe).skills[0].id, kHeal, "the heal probe uses the genuine 20309");
    check_native(ctx.getPet(kFoe).skills[0], 43, {3});
    check_clear(ctx);

    const auto from_attack = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::SelectSkill, 1);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    const int hp = active(ctx, kFoe).hp();
    CHECK(hp > 0 && kMaxHp - hp >= kHealAmount, "a real nonlethal 10037 attack opened the healing deficit");
    CHECK_EQ(count_events(ctx, from_attack, [hp](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount == kMaxHp - hp;
    }), 1, "the deficit is actual attack damage, not a fixture HP mutation");

    const auto from_cast = ctx.tape_.samples().size();
    const int start = ctx.roundCount;
    const int pp = active(ctx, kFoe).skills[0].pp;
    auto oracle = ctx.rng();
    CHECK(oracle.next() % 100 < kAccuracy, "the original 95% carrier will hit on its real seeded draw");
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, start + 1, "the blocker and healing probe completed one real round");
    CHECK_EQ(skill.pp, skill.maxPP - 1, "the genuine blocker spent PP");
    CHECK_EQ(ctx.ws.preemptive_right, PreemptiveRight::SEER_ROBOT_1, "the blocker moved before the target heal");
    CHECK(ctx.rng().state() == oracle.state() && ctx.rng().draw_count() == oracle.draw_count(),
          "the block cast consumed only its original accuracy draw");
    const auto* ticket = live_block(ctx);
    CHECK(ticket, "the actual HIT node installed a live 679 ticket");
    check_ticket(ctx, *ticket, start);
    check_heal(ctx, from_cast, hp, pp, 0);
    return start;
}

void test_heal_block() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const int start = cast_block(mother);
    CHECK_EQ(cast_block(direct), start, "independent same-seed FSM reached the same blocked decision");
    const auto& root = mother.context();
    const int handle = live_block(root)->source_id;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the independent post-cast state matches");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto* ticket = live_block(replay);
    CHECK(ticket, "679 clone materialized the HEAL_BLOCK ticket in rule_center_");
    check_ticket(replay, *ticket, start);
    CHECK_EQ(ticket->source_id, handle, "the cloned ticket retained its handle");
    const Checkpoint cloned(replay);
    const auto& visible = cloned.state.at("ruleTickets");
    CHECK(std::any_of(visible.begin(), visible.end(), [handle](const auto& e) {
        return e.at("sourceEffectId") == kEffect && e.at("subtype") == kSubtype && e.at("target") == kFoe &&
               e.at("grantId") == handle && e.at("expired") == false;
    }), "fullstate exposes the original 679 ticket as live in the clone");
    parked.matches(replay, "clone inherited the full blocked decision");

    auto sibling = mother.clone();
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    submit(*sibling, kOwner, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kFoe], 1, "only the sibling replaced the heal-blocked pet");
    check_clear(swapped);
    CHECK_EQ(swapped.seerRobot[kFoe].elfPets[0].hp(), active(root, kFoe).hp(), "the old target kept its genuine wound on the bench");
    parked.matches(root, "switching in the sibling did not alter the source ticket");
    parked.matches(replay, "switching in the sibling did not alter the replay ticket");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork input never advances direct play");
        parked.matches(root, "fork input never advances the mother");
        CHECK(live_block(root) && live_block(root)->source_id == handle, "the mother's original live ticket stays parked");
        switched.matches(swapped, "fork input never advances the switched branch");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "same-seed FSM matches after every input");
        CHECK_EQ(replay.ws.last_heal_amount[kFoe], direct.context().ws.last_heal_amount[kFoe], "actual heal ledgers agree");
    };
    for (int offset = 1; offset <= kRounds; ++offset) {
        CHECK_EQ(replay.roundCount, start + offset, "replay probes the final live round and the exact end round");
        const bool blocked = offset < kRounds;
        CHECK_EQ(live_block(replay) != nullptr, blocked, "ticket is live only before its exclusive end round");
        const auto from = replay.tape_.samples().size();
        const int hp = active(replay, kFoe).hp();
        const int pp = active(replay, kFoe).skills[0].pp;
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill);
        fresh_decision(replay);
        fresh_decision(direct.context());
        check_heal(replay, from, hp, pp, blocked ? 0 : kHealAmount);
    }
    CHECK_EQ(replay.roundCount, start + kRounds + 1, "two replayed rounds crossed 679's natural expiry");
    check_clear(replay);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_heal_block();
}
