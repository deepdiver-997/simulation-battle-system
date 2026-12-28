// 1258 audit: real 31846 [1048:50,769:50,1258:280,1] and real 38364 [1798:100,0,1].
// SQLite plus the loaded native registry are the oracles; no effects, PP or hit flags are replaced.
#include "clone_audit_harness.h"

#include <effects/effect_unit.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kLead = 0, kReserve = 1;
constexpr int kEffect = 1258, kMove = 31846, kPlain = 10037, kPressure = 38364, kPoisonMove = 24951;
constexpr int kThreshold = 280, kHp = 4000, kPara = int(AbnormalStatusId::Paralysis), kPoison = int(AbnormalStatusId::Poison);
constexpr unsigned kSeed = 1234;
constexpr auto kFirstEnd = State::BATTLE_FIRST_ACTION_END, kSecondEnd = State::BATTLE_SECOND_ACTION_END;

std::array<SeerRobot, 2> fixture(bool first, int attack) {
    const auto owner = scenario::make_pet(3577, "1258 caster", {kMove,kPlain,kPoisonMove,kPlain,kPlain}, first ? 220 : 100, attack, kHp);
    const auto reserve = scenario::make_pet(3, "healthy reserve", {kPlain,kPlain,kPlain,kPlain,kPlain}, 125, 100, kHp);
    const auto foe = scenario::make_pet(2, "Modern pressure caster", {kPressure,kPlain,kPlain,kPlain,kPlain}, 155, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}), SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& c, int side) { return c.seerRobot[side].elfPets[c.on_stage[side]]; }
auto cursor(const BattleContext& c) { return std::pair{c.rng().state(), c.rng().draw_count()}; }

void check_carriers(const BattleContext& c) {
    const auto& move = pet(c, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 90 &&
              move.priority == 0 && !move.must_hit && move.critical_strike_rate == 0 && move.pp == 5 &&
              move.maxPP == 5 && move.carryEffects.empty() && move.effectBranches().size() == 1 && hit.size() == 3,
          "31846 is the full original 90-accuracy, five-PP physical hit");
    const std::array ids{1048, 769, kEffect};
    const std::array payload{std::vector{0,1,50}, std::vector{0,1,50}, std::vector{0,1,kThreshold,1}};
    for (int i = 0; i < 3; ++i) {
        const auto& node = hit[i];
        const auto& e = node.effect;
        const auto winner = EffectFactory::getInstance().createEffect(ids[i]);
        CHECK(node.registerState == State::BATTLE_FIRST_SKILL_EFFECT && e.id == ids[i] && e.left_round == 0 &&
                  winner && winner->logic == e.logic && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  e.args.owned_int_args == payload[i] && e.args.owned_vec_offsets.empty() && EffectFactory::is_clone_audited(e),
              "retain the actual audited native registry winner, HIT order, and original flat slice for " << ids[i]);
    }
    const auto& foe = pet(c, kFoe).skills[0];
    const auto& pressure = foe.effectBranches().at(SkillExecResult::HIT);
    CHECK(foe.id == kPressure && foe.type == SkillType::Physical && foe.power == 120 && foe.priority == 0 &&
              foe.accuracy == 95 && !foe.must_hit && foe.maxPP == 10 && foe.critical_strike_rate == 0 &&
              foe.carryEffects.empty() && foe.effectBranches().size() == 1 && pressure.size() == 1,
          "38364 is the complete finite-PP original anomaly pressure attack");
    const auto& e = pressure.front().effect;
    const auto& ref = e.args.parsed_unit;
    const auto* unit = ref.program ? ref.program->unit_at(ref.root_index) : nullptr;
    CHECK((pressure.front().registerState == State::BATTLE_FIRST_SKILL_EFFECT && e.id == 1798 &&
              Skills::is_parsed_unit_effect(e) && e.args.owned_int_args == std::vector{0,1,100,kPara,1} &&
              unit && ref.program->units().size() == 1 && unit->primary_tag == PrimitiveTag::Anomaly && unit->condition == UnitCondition::None &&
              unit->target == 1 && unit->param0 == kPara && unit->param1 == 2 && unit->chance_value == 100 &&
              unit->on_success == -1 && unit->on_immune == -1 && unit->on_blocked == -1 && unit->on_other == -1),
          "loaded 1798 really makes a single immediate 100% Modern Paralysis attempt");
    const auto& plain = pet(c, kFoe).skills[1];
    CHECK(plain.id == kPlain && plain.must_hit && plain.maxPP == 20 && plain.effectBranches().empty(), "the casting-round reply is an authentic plain attack");
}

const RuleTicket* ward(const BattleContext& c) {
    const RuleTicket* result = nullptr;
    for (const auto& t : c.rule_center_.entries()) {
        if (t.source_effect_id != kEffect) continue;
        CHECK(!result, "only one genuine 1258 ticket exists");
        result = &t;
    }
    return result;
}

int check_ward(const BattleContext& c, int cast_round) {
    const auto* t = ward(c);
    CHECK(t && t->category == RuleCategory::IMMUNE && t->subtype == int(ImmunityType::ANOMALY) &&
              t->scope == EffectScope::ON_STAGE && t->source_owner == kOwner && t->target == kOwner && t->source_slot == -1 &&
              t->tier == int(ImmunityTier::Modern) && t->immunity_alias == kEffect && t->source_id > 0 &&
              t->coverage == coverage_all() && t->anomaly_mask == 0 && !t->soul && !t->condition && !t->pool_mod &&
              !t->anomaly_condition && !t->anomaly_roll && t->register_round == cast_round &&
              t->remaining_counts == 1 && t->remaining_rounds == 99,
          "actual ACTION_END grants the one-count ON_STAGE Modern ANOMALY ticket, with the original 99-round lifetime");
    CHECK(c.is_immune(kOwner, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kPara) &&
              c.is_immune(kOwner, ImmunityType::ANOMALY, State::BATTLE_SECOND_SKILL_EFFECT, kPara) &&
              !c.rule_center_.has_reflect(kOwner), "ticket covers both orders without reflecting");
    return t->source_id;
}

void check_nodes(const BattleContext& c, int cast_round) {
    const auto& cast = c.seerRobot[kOwner].elfPets[kLead].skills[0].effectBranches().at(SkillExecResult::HIT)[2].effect;
    for (const State state : {kFirstEnd,kSecondEnd}) {
        int found = 0;
        for (const auto& [key, ce] : c.skills_effects.at(state, kOwner)) {
            if (ce.getEffectId() != kEffect) continue;
            ++found;
            const auto& e = *ce.getEffect();
            const auto& a = e.args;
            CHECK((ce.owner() == kOwner && ce.source_id_ == kEffect && ce.scope_ == EffectScope::ON_STAGE &&
                      ce.valid_id_ == c.round_effect_valid_id[kOwner] && ce.getRegisteredRound() == cast_round &&
                      ce.getDurationRounds() == -1 && !ce.once_ && !ce.isExpired(c.roundCount) &&
                      e.logic == cast.logic && e.left_round == -1 && EffectFactory::is_clone_audited(e) &&
                      !Skills::is_parsed_unit_effect(e) && !a.extra && !a.parsed_unit.program &&
                      a.owned_int_args == std::vector{0,1,0,cast_round,kThreshold,1} &&
                      a.owned_vec_offsets == std::vector{0} && a.owned_vec_sizes == std::vector{6} &&
                      a.int_args == a.owned_int_args.data() && a.vec_offsets == a.owned_vec_offsets.data() &&
                      a.vec_sizes == a.owned_vec_sizes.data()),
                  "both physically retained legacy END nodes keep their payload/lifetime and pass native owned admission");
        }
        CHECK_EQ(found, 1, "exactly one 1258 node physically remains in each normal END bucket");
    }
}

// Submit actual client packets with the FSM's existing single-step control, not a test action, callback or grant.
struct TimingBattle {
    scenario::StubControlBlock cb;
    BattleFsm fsm{false};
    BattleContext c;
    explicit TimingBattle(const std::array<SeerRobot,2>& team, unsigned seed = kSeed) : c(&cb, team.data(), false, seed) {
        c.enable_tape(true);
        fsm.run(&c);
        fresh_decision(c);
    }
    void select(int side, int slot) {
        const int packet[]{side, int(BattleFsm::ActionType::SELECT_SKILL), slot, 0};
        const auto* bytes = reinterpret_cast<const char*>(packet);
        c.m_buffer.assign(bytes, bytes + sizeof(packet));
        c.is_empty = false;
        step();
    }
    void step() {
        c.debug_step_mode = true;
        fsm.run(&c);
        c.debug_step_mode = false;
    }
};

void check_hit(const BattleContext& c, std::size_t start, bool first, int raw, int landed, bool poisoned = false) {
    const State damage_state = first ? State::BATTLE_FIRST_ATTACK_DAMAGE : State::BATTLE_SECOND_ATTACK_DAMAGE;
    int hits = 0, red = 0, poison = 0;
    for (std::size_t i = start; i < c.tape_.samples().size(); ++i) {
        const auto& sample = c.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.type == EventType::EVENT_HIT && e.actor == kOwner && e.target == kFoe) ++hits;
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.target != kFoe) continue;
            if (e.actor == kOwner && e.damage_kind == int(DamageKind::NORMAL)) {
                CHECK(sample.state == int(damage_state) && e.amount == landed && sample.resolved_damage == landed,
                      "normal red lands at the selected mover's actual normal attack damage stage");
                red += e.amount;
            } else {
                CHECK(poisoned && e.actor == kFoe && e.damage_kind == int(DamageKind::TRUE_DMG), "only the Poison control has a separate true-damage channel");
                poison += e.amount;
            }
        }
    }
    CHECK(hits == 1 && red == landed && poison == (poisoned ? kHp / 8 : 0) && c.ws.raw_attack_damage[kOwner] == raw &&
              count_events(c, start, [](const BattleEvent& e) { return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kMove; }) == 1,
          "one actual 31846 hit, one exact positive raw/landed-red value, and no mixing of separate Poison damage");
}

void timing(bool first, int attack, int landed, bool poisoned = false, unsigned seed = kSeed) {
    TimingBattle b(fixture(first, attack), seed);
    auto& c = b.c;
    check_carriers(c);
    if (poisoned) {
        check_native(pet(c,kOwner).skills[2], 11, {100});
        const int round = c.roundCount;
        b.select(kOwner, 2);
        b.select(kFoe, 1);
        b.fsm.run(&c);
        fresh_decision(c);
        CHECK(c.has_active_abnormal_status(kFoe,kPoison) && c.get_abnormal_status_end_round(kFoe,kPoison) == round+2 &&
                  pet(c,kOwner).skills[2].pp == 4 && !ward(c), "the original Poison move makes 1048 eligible without granting a 1258 ticket");
    }
    const auto start = c.tape_.samples().size();
    const int round = c.roundCount, foe_pp = pet(c,kFoe).skills[1].pp, hp = pet(c,kFoe).hp();
    auto witness = c.rng();
    if (!first) witness.next(); // earlier 10037 variance
    const int accuracy = witness.next() % 100;
    const int variance = 217 + witness.next() % 39;
    if (first) witness.next();  // later 10037 variance
    const int base = static_cast<int>((0.84 * attack / 100.0 * 150 + 2) * variance / 255.0);
    // 769 is inside the formula; 1048 amplifies only after the raw threshold ledger is written.
    const int raw = poisoned ? base : landed;
    CHECK(accuracy < 90 && base * 150 / 100 == landed, "the unmodified 90-accuracy roll hits and one correct +50% co-carrier gives exact landed red");
    b.select(kOwner, 0);
    b.select(kFoe, 1);
    int visited_end = 0, births = 0, expected_seq = -1;
    for (int i = 0; !c.need_input() && i < 120; ++i) {
        const auto state = c.currentState;
        const bool was = ward(c) != nullptr;
        b.step();
        const bool now = ward(c) != nullptr;
        if (state == kFirstEnd || state == kSecondEnd) {
            visited_end |= state == kFirstEnd ? 1 : 2;
            CHECK(c.tape_.samples().back().state == int(state), "the real FSM recorded the actual normal END state");
        }
        if (now && !was) {
            ++births;
            CHECK(state == (first ? kFirstEnd : kSecondEnd) && raw > kThreshold &&
                      c.ws.raw_attack_damage[kOwner] == raw && pet(c,kOwner).skills[0].pp == 4,
                  "1258 first becomes visible at the correct normal ACTION_END, never at HIT or damage");
            CHECK(visited_end == (first ? 1 : 3), "the other actual end was not mistaken for the owner's end");
            check_ward(c, round);
            expected_seq = c.tape_.samples().back().seq;
        }
        CHECK(!was || now, "ordinary reply does not use the ticket");
    }
    fresh_decision(c);
    CHECK(visited_end == 3 && c.roundCount == round+1 && c.is_second_mover(kOwner) == !first &&
              births == int(raw > kThreshold) && bool(ward(c)) == (raw > kThreshold),
          "both real ACTION_END states executed, but only strictly above 280 grants a ticket");
    CHECK(cursor(c) == std::pair(witness.state(),witness.draw_count()) && pet(c,kOwner).skills[0].pp == 4 &&
              pet(c,kFoe).skills[1].pp == foe_pp-1 && hp-pet(c,kFoe).hp() == landed + (poisoned ? kHp/8 : 0),
          "both genuine attacks spent finite PP; HP and natural accuracy+variance reconcile without extra draws");
    const auto& markers = c.attack_boost_grants[kOwner];
    CHECK(poisoned ? markers.empty() : (markers.size()==1 && markers[0].source_effect_id == 769 && markers[0].pct == 50 && markers[0].remaining == 1),
          "healthy target triggers 769, but actual Poison selects 1048 instead of stacking 769");
    check_hit(c, start, first, raw, landed, poisoned);
    check_nodes(c, round);
    std::cout << "[1258] timing: " << (first ? "FIRST" : "SECOND") << " raw=" << raw << " landed=" << landed << " hitRoll=" << accuracy
              << " co-carrier=" << (poisoned ? 1048 : 769) << " ticket=" << births << " endSeq=" << expected_seq << std::endl;
}

struct Exact {
    Checkpoint checkpoint;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    std::array<int,2> raw;
    explicit Exact(const BattleContext& c) : checkpoint(c), timers(c.abnormal_status_end_round), rng(cursor(c)),
        raw{c.ws.raw_attack_damage[0],c.ws.raw_attack_damage[1]} {}
    void matches(const BattleContext& c, const char* label) const {
        checkpoint.matches(c,label);
        CHECK(timers == c.abnormal_status_end_round && rng == cursor(c) && (raw == std::array{c.ws.raw_attack_damage[0],c.ws.raw_attack_damage[1]}),
              label << ": exact raw anomaly timers, red and RNG agree");
    }
};

int cast(Source& game, bool first) {
    const auto& c = game.context();
    check_carriers(c);
    CHECK(!ward(c) && !c.has_any_active_abnormal_status(kOwner) && !c.has_any_active_abnormal_status(kFoe), "the original caster starts without immunity or anomalies");
    const auto from = c.tape_.samples().size();
    const int round = c.roundCount;
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(c);
    CHECK(c.roundCount == round+1 && pet(c,kOwner).skills[0].pp == 4 && pet(c,kFoe).skills[1].pp == 19 &&
              c.is_second_mover(kOwner) == !first && kHp-pet(c,kFoe).hp() == 282, "the unmodified native cast and reply actually hit and spend PP");
    check_hit(c,from,first,282,282);
    check_ward(c,round);
    check_nodes(c,round);
    return round;
}

void pressure(auto& game, bool blocked, bool swap, int expected_roll, bool first_replay = false) {
    const auto& c = game.context();
    const auto begin = c.tape_.samples().size();
    const int round = c.roundCount, pp = pet(c,kFoe).skills[0].pp, prior_epoch = c.round_effect_valid_id[kOwner];
    const int slot = swap ? kReserve : kLead;
    const int hp = c.seerRobot[kOwner].elfPets[slot].hp(), old_lead = c.seerRobot[kOwner].elfPets[kLead].hp();
    auto witness = c.rng();
    CHECK_EQ(witness.next()%100,expected_roll,"natural 38364 accuracy roll is from the real branch RNG");
    CHECK(expected_roll < pet(c,kFoe).skills[0].accuracy,"genuine pressure is not made must-hit");
    witness.next(); // real damage variance; 100% anomaly has no additional roll
    submit(game,kOwner,swap ? Action::ChoosePet : Action::Skip,swap ? kReserve : 0);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(c);
    CHECK(c.roundCount == round+1 && c.on_stage[kOwner] == slot && pet(c,kFoe).skills[0].pp == pp-1 &&
              cursor(c) == std::pair(witness.state(),witness.draw_count()), "the complete 38364 hits through real RNG and finite PP");
    const auto result = [&](EventType type) { return count_events(c,begin,[&](const auto& e) {
        return e.type == type && e.actor == kFoe && e.target == kOwner && e.amount == kPara;
    }); };
    const int immuned = result(EventType::EVENT_ANOMALY_IMMUNED);
    if (first_replay) CHECK_EQ(immuned,1,"1258_CLONE_FIRST_PRESSURE_WARDED: the copied actual count must block the first real Modern Paralysis");
    CHECK_EQ(immuned,int(blocked),"real 38364 attempt produces the expected Modern immunity event");
    CHECK_EQ(result(EventType::EVENT_ANOMALY_APPLIED),int(!blocked),"only an unprotected target receives actual Modern Paralysis");
    CHECK(c.ws.anomaly_applied_by_opponent[kOwner] && c.has_active_abnormal_status(kOwner,kPara) == !blocked &&
              c.get_abnormal_status_end_round(kOwner,kPara) == (blocked ? 0 : round+2) && !ward(c),
          "the first protected attempt consumes the only count; an unprotected target retains the actual raw timer");
    int red = 0, result_seq = -1, hit_seq = -1, red_seq = -1;
    for (std::size_t i = begin; i < c.tape_.samples().size(); ++i) {
        const auto& sample = c.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.actor != kFoe || e.target != kOwner) continue;
            if (e.type == EventType::EVENT_HIT) hit_seq = sample.seq;
            if (e.type == (blocked ? EventType::EVENT_ANOMALY_IMMUNED : EventType::EVENT_ANOMALY_APPLIED)) result_seq = sample.seq;
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            CHECK(sample.pet_slot[kOwner] == slot && e.damage_kind == int(DamageKind::NORMAL) && e.amount > 0,
                  "1258 never stops the genuine normal red damage, including against the switched slot");
            red += e.amount;
            red_seq = sample.seq;
        }
    }
    CHECK(hit_seq >= 0 && hit_seq < result_seq && result_seq < red_seq && red == c.ws.raw_attack_damage[kFoe] &&
              hp-pet(c,kOwner).hp() == red && count_events(c,begin,[](const auto& e) {
                  return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == kPressure;
              }) == 1, "pressure tape resolves one real hit, anomaly outcome and ordinary red in order");
    if (swap) {
        CHECK(c.round_effect_valid_id[kOwner] != prior_epoch && c.seerRobot[kOwner].elfPets[kLead].hp() == old_lead,
              "actual replacement invalidates the old ON_STAGE epoch without damaging the benched lead");
        for (const auto st : {kFirstEnd,kSecondEnd}) {
            CHECK(std::ranges::none_of(c.skills_effects.at(st,kOwner),[](const auto& pair) { return pair.second.getEffectId() == kEffect; }),
                  "true switch cleanup removes both old lead END nodes");
        }
    }
    std::cout << "[1258] pressure: round=" << round << " slot=" << slot << " hitRoll=" << expected_roll << " red=" << red
              << " blocked=" << blocked << " rawParaEnd=" << c.get_abnormal_status_end_round(kOwner,kPara)
              << " PP=" << pet(c,kFoe).skills[0].pp << std::endl;
}

void continuation(bool first) {
    const auto teams = fixture(first,first ? 173 : 167);
    Source mother(teams,kSeed), direct(teams,kSeed);
    const auto& root = mother.context();
    const int round = cast(mother,first);
    CHECK_EQ(cast(direct,first),round,"independent same-seed native cast anchors the same decision");
    const Exact parked(root);
    parked.matches(direct.context(),"independent initial 31846 state and whole tape");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& switched = sibling->context();
    for (const auto* branch : {&replay,&switched}) {
        CHECK_EQ(check_ward(*branch,round),ward(root)->source_id,"clone keeps the genuine one-count handle");
        check_nodes(*branch,round);
        const auto shown = nlohmann::json::parse(branch->getFullStateJson()).at("ruleTickets");
        CHECK(std::ranges::any_of(shown,[&](const auto& t) {
            return t.at("sourceEffectId") == kEffect && t.at("grantId") == ward(root)->source_id &&
                   t.at("subtype") == int(ImmunityType::ANOMALY) && t.at("counts") == 1 && t.at("rounds") == 99;
        }), "fullstate shows the exact original 1258 count and lifetime");
        parked.matches(*branch,"admitted clone retains both nodes, the ticket, the RNG and the entire tape");
    }
    std::cout << "[1258] clone admission: " << (first ? "FIRST" : "SECOND") << " handle=" << ward(root)->source_id
              << " count=1 nodes=2 round=" << replay.roundCount << std::endl;
    pressure(*sibling,false,true,17);
    const Exact alternative(switched);
    parked.matches(root,"a real switch and successful Paralysis have no effect on the mother");
    parked.matches(replay,"a real switch and successful Paralysis do not spend the other clone's charge");
    for (bool blocked : {true,false}) {
        const Exact before(replay);
        const int hit_roll = blocked ? 17 : 58;
        pressure(direct,blocked,false,hit_roll);
        before.matches(replay,"an independently played input cannot advance the parked clone");
        pressure(*fork,blocked,false,hit_roll,blocked);
        Exact(direct.context()).matches(replay,"independent same-seed continuation agrees on full state, raw timers, PP, red, RNG and complete tape");
        parked.matches(root,"actual consumption and later applied Paralysis do not advance the mother");
        alternative.matches(switched,"neither paired continuation advances the switched sibling");
    }
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    timing(true,172,279);
    timing(true,169,280,false,1235);
    timing(false,165,279);
    timing(false,166,280);
    timing(true,173,282);
    timing(false,167,282);
    timing(true,174,294,true);
    continuation(true);
    continuation(false);
}
