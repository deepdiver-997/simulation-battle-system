// Effect 1440: SQLite 28169 carries native [585,1440,843] /
// [0,1,2,1,0,0 | 1 | 1,3]. It grants exactly one Modern anomaly immunity.
// Real 38364 is the currently admitted parsed [1798:100,0,1]: this parser
// executes its 100% Paralysis immediately on HIT, not a custom next-round node.
#include "clone_audit_harness.h"

#include <effects/effect_unit.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kWardMove = 28169;
constexpr int kPressure = 38364;
constexpr int kBasic = 10037;
constexpr int kWard = 1440;
constexpr int kPara = static_cast<int>(AbnormalStatusId::Paralysis);
constexpr int kAnomaly = static_cast<int>(ImmunityType::ANOMALY);
constexpr int kModern = static_cast<int>(ImmunityTier::Modern);
constexpr int kHp = 1600;
constexpr unsigned int kSeed = 1234u;
// Engine stage order: Attack, Special Attack, Defense, Special Defense, Speed, Accuracy.
constexpr std::array<int, BattleContext::kAbilityLevelSlotCount> kBoosts{0, 2, 1, 1, 0, 0};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit ward user", {kWardMove, kBasic, kBasic, kBasic, kBasic}, 100, 90, kHp);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 85, kHp);
    const auto foe = scenario::make_pet(3, "audit pressure user", {kPressure, kBasic, kBasic, kBasic, kBasic}, 220, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active_pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_levels(const BattleContext& ctx, bool boosted) {
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat], boosted ? kBoosts[stat] : 0, "owner stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kOwner][stat], boosted ? kBoosts[stat] : 0, "owner stage view in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kFoe][stat], 0, "pressure user's stages are unchanged");
    }
}

void check_carriers(const BattleContext& ctx) {
    const auto& ward = active_pet(ctx, kOwner).skills[0];
    const auto& branches = ward.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(ward.id == kWardMove && ward.type == SkillType::Attribute && ward.power == 0 && ward.accuracy == 95 &&
              ward.must_hit && ward.maxPP == 5 && ward.carryEffects.empty() &&
              branches.size() == 1 && hit != branches.end() && hit->second.size() == 3,
          "retain the complete original 28169 status carrier");
    const auto clause = [&](int index, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[index];
        const auto& effect = node.effect;
        const auto& ints = effect.args.owned_int_args;
        CHECK(node.registerState == State::BATTLE_FIRST_SKILL_EFFECT && effect.id == id && effect.left_round == 0 &&
                  EffectFactory::is_clone_audited(effect) && !Skills::is_parsed_unit_effect(effect) && !effect.args.extra &&
                  ints.size() == payload.size() + 2 && std::equal(payload.begin(), payload.end(), ints.begin() + 2),
              "all original 28169 native clauses and their exact arguments are present: " << id);
    };
    clause(0, 585, {0, 1, 2, 1, 0, 0});
    clause(1, kWard, {1});
    clause(2, 843, {1, 3});

    const auto& pressure = active_pet(ctx, kFoe).skills[0];
    const auto& pressure_branches = pressure.effectBranches();
    const auto parsed = pressure_branches.find(SkillExecResult::HIT);
    CHECK(pressure.id == kPressure && pressure.type == SkillType::Physical && pressure.power == 120 &&
              pressure.accuracy == 95 && !pressure.must_hit && pressure.maxPP == 10 && pressure.carryEffects.empty() &&
              pressure_branches.size() == 1 && parsed != pressure_branches.end() && parsed->second.size() == 1,
          "38364 is the whole original pressure attack, with only the DB 1798 clause");
    const auto& node = parsed->second.front();
    const auto& effect = node.effect;
    CHECK((node.registerState == State::BATTLE_FIRST_SKILL_EFFECT && effect.id == 1798 &&
              Skills::is_parsed_unit_effect(effect) && !effect.args.extra &&
              effect.args.owned_int_args == std::vector{0, 1, 100, kPara, 1}),
          "38364 uses the already-admitted parsed handler without changing its payload");
    const auto& ref = effect.args.parsed_unit;
    const auto* root = ref.program ? ref.program->unit_at(ref.root_index) : nullptr;
    CHECK(root && ref.program->units().size() == 1 && root->primary_tag == PrimitiveTag::Anomaly &&
              root->target == 1 && root->param0 == kPara && root->param1 == 2 && root->chance_value == 100 &&
              root->condition == UnitCondition::None && root->on_success == -1 && root->on_immune == -1 &&
              root->on_blocked == -1 && root->on_other == -1,
          "current parsed 1798 is an immediate Modern Paralysis attempt without an executable fallback");
}

const RuleTicket* ward_ticket(const BattleContext& ctx) {
    const RuleTicket* result = nullptr;
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id != kWard) continue;
        CHECK(!result, "1440 has only one source-tagged ticket");
        result = &ticket;
    }
    return result;
}

void check_live_ward(const BattleContext& ctx, const RuleTicket& ticket, int cast_round) {
    CHECK(ticket.category == RuleCategory::IMMUNE && ticket.subtype == kAnomaly && ticket.tier == kModern &&
              ticket.source_owner == kOwner && ticket.target == kOwner && ticket.scope == EffectScope::ON_STAGE &&
              ticket.immunity_alias == kWard && ticket.source_id > 0 && !ticket.soul &&
              !ticket.anomaly_condition && !ticket.anomaly_roll && ticket.anomaly_mask == 0 &&
              ticket.coverage == coverage_all() && ticket.register_round == cast_round &&
              ticket.remaining_rounds == 0 && ticket.remaining_counts == 1,
          "1440 is a data-only one-use Modern ward for all anomalies, not a duration or reflect ticket");
    CHECK(ctx.is_immune(kOwner, ImmunityType::ANOMALY, State::BATTLE_SECOND_SKILL_EFFECT, kPara) &&
              !ctx.rule_center_.has_reflect(kOwner), "the live ticket protects the owner without a reflect hook");
}

bool live_priority(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kOwner);
    return std::ranges::any_of(bucket, [&](const auto& entry) {
        const auto& node = entry.second;
        return node.getEffectId() == 843 && node.isRoundEffect() && !node.isActionOneShot() &&
               !node.isExpired(ctx.roundCount) && node.valid_id_ == ctx.round_effect_valid_id[kOwner];
    });
}

int cast_ward(Source& source) {
    const auto& ctx = source.context();
    check_carriers(ctx);
    check_levels(ctx, false);
    CHECK(!ward_ticket(ctx), "no ticket existed before the original status cast");
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const int pp = active_pet(ctx, kOwner).skills[0].pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the full 28169 cast completed a round");
    CHECK_EQ(active_pet(ctx, kOwner).skills[0].pp, pp - 1, "28169 actually spent a use");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kWardMove && e.used_attribute;
    }), 1, "the whole original status skill executed");
    check_levels(ctx, true);
    CHECK(live_priority(ctx), "the companion 843 is live for the next round only");
    const auto* ticket = ward_ticket(ctx);
    CHECK(ticket, "real 28169 granted its source-tagged 1440 ticket");
    check_live_ward(ctx, *ticket, round);
    return round;
}

void check_pressure(const BattleContext& ctx, std::size_t begin, int round, int old_pp,
                    int hp_before, bool blocked, bool priority) {
    CHECK_EQ(ctx.roundCount, round + 1, "real 38364 completed one round");
    CHECK_EQ(active_pet(ctx, kFoe).skills[0].pp, old_pp - 1, "pressure attack actually spent PP");
    const int base_priority = active_pet(ctx, kOwner).skills[0].priority;
    const int expected_priority = base_priority + (priority ? 3 : 0);
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], expected_priority, "the 843 window adds three over the real base priority only once");
    CHECK(ctx.ws.preemptive_right == (expected_priority > 0 ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
          "the original +1 base priority remains; the zero-priority reserve instead loses on speed");
    CHECK(ctx.ws.anomaly_applied_by_opponent[kOwner], "parsed 1798 entered the Modern anomaly primitive even when blocked");
    CHECK(!ward_ticket(ctx) && !ctx.is_immune(kOwner, ImmunityType::ANOMALY, State::BATTLE_SECOND_SKILL_EFFECT, kPara),
          "the only 1440 charge is gone, leaving no lingering duration immunity");
    CHECK(!live_priority(ctx), "the one-round priority companion has expired or been cleared by the switch");

    enum Step { Used, Hit, Immune, Applied, Control, Red };
    std::vector<Step> observed;
    int red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_ANOMALY_APPLIED || e.type == EventType::EVENT_ANOMALY_IMMUNED) {
                CHECK(e.actor == kFoe && e.target == kOwner && e.amount == kPara,
                      "one real Modern Paralysis result with no reflection or secondary status");
                observed.push_back(e.type == EventType::EVENT_ANOMALY_IMMUNED ? Immune : Applied);
            } else if (e.type == EventType::EVENT_CONTROLLED) {
                CHECK(e.actor == kFoe && e.target == kOwner, "only the unprotected owner is controlled");
                observed.push_back(Control);
            } else if (e.actor == kFoe && e.target == kOwner) {
                if (e.type == EventType::EVENT_SKILL_USED && e.skill_id == kPressure) observed.push_back(Used);
                if (e.type == EventType::EVENT_HIT) observed.push_back(Hit);
                if (e.type == EventType::EVENT_TAKE_DAMAGE) {
                    CHECK(e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount > 0,
                          "the original physical attack deals red damage whether the anomaly is warded or not");
                    red += e.amount;
                    observed.push_back(Red);
                }
            }
        }
    }
    const auto expected = blocked ? std::vector<Step>{Used, Hit, Immune, Red}
                                  : std::vector<Step>{Used, Hit, Applied, Control, Red};
    CHECK(observed == expected, "38364 hits before exactly one anomaly resolution, then lands its red segment");
    CHECK(red > 0 && active_pet(ctx, kOwner).hp() == hp_before - red, "1440 only wards the anomaly, not red damage");
    CHECK_EQ(ctx.abnormal_status_end_round[kOwner][kPara], blocked ? 0 : round + 2,
             "first protected cast leaves no timer; the next unprotected cast lands real Paralysis");
    CHECK(ctx.has_active_abnormal_status(kOwner, kPara) == !blocked, "only the unprotected result is active at the decision");
    CHECK_EQ(ctx.abnormal_status_end_round[kFoe][kPara], 0, "there is no reflection into the pressure user");
}

void test_count_ward() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const int cast_round = cast_ward(mother);
    CHECK_EQ(cast_ward(direct), cast_round, "independent same-seed FSM grants the same real ticket");
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "same-seed independent post-28169 decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto* ticket = ward_ticket(replay);
    CHECK(ticket && ticket->remaining_counts == 1,
          "1440 clone materialized the one-use Modern anomaly ward in rule_center_");
    check_live_ward(replay, *ticket, cast_round);
    CHECK_EQ(ticket->source_id, ward_ticket(ctx)->source_id, "the cloned ward keeps the exact rule handle");
    parked.matches(replay, "cloned decision retains the full carrier state and tape");
    const auto shown = nlohmann::json::parse(replay.getFullStateJson()).at("ruleTickets");
    CHECK(std::ranges::any_of(shown, [&](const auto& e) {
        return e.at("sourceEffectId") == kWard && e.at("subtype") == kAnomaly && e.at("tier") == kModern &&
               e.at("counts") == 1 && e.at("rounds") == 0 && e.at("grantId") == ticket->source_id;
    }), "fullstate shows the one-use 1440 ticket, not a duration");

    auto sibling = mother.clone();
    const auto& switched = sibling->context();
    const auto sibling_begin = switched.tape_.samples().size();
    const int sibling_pp = active_pet(switched, kFoe).skills[0].pp;
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "the sibling alone replaced the warded pet");
    check_levels(switched, false);
    check_pressure(switched, sibling_begin, cast_round + 1, sibling_pp, kHp, false, false);
    parked.matches(ctx, "sibling switch and pressure leave the mother parked with its charge");
    parked.matches(replay, "sibling switch and pressure leave the replay charge untouched");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "a fork input did not advance independent play");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "clone and independent FSM match after each input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "both copies agree on raw anomaly timers after each input");
        parked.matches(ctx, "replay did not advance or spend the mother's charge");
        sibling_parked.matches(switched, "replay did not advance the switched sibling");
    };
    for (bool blocked : {true, false}) {
        const auto begin = replay.tape_.samples().size();
        const int round = replay.roundCount;
        const int pp = active_pet(replay, kFoe).skills[0].pp;
        const int hp = active_pet(replay, kOwner).hp();
        auto rng = replay.rng();
        CHECK_EQ(rng.next() % 100, blocked ? 38 : 78, "the original 95-accuracy 38364 has a natural hit on each attempt");
        rng.next();  // Parsed 100% and the ward consume no RNG; the attack still rolls red variance.
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill);
        fresh_decision(replay);
        fresh_decision(direct.context());
        CHECK(replay.rng().state() == rng.state() && replay.rng().draw_count() == rng.draw_count(),
              "only the real accuracy and red variance draws occur on either ward result");
        check_levels(replay, true);
        check_pressure(replay, begin, round, pp, hp, blocked, blocked);
    }
    CHECK_EQ(replay.roundCount, cast_round + 3, "both pressure rounds replayed after the cloned decision");
    CHECK(ward_ticket(ctx) && ward_ticket(ctx)->remaining_counts == 1 && ctx.abnormal_status_end_round[kOwner][kPara] == 0,
          "the mother still has an unused ward and has never received a pressure cast");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_count_ward();
}
