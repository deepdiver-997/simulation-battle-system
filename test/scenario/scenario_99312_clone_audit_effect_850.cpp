// Effect 850, evidence: local official DB moves 25501 / 26741 and scenario_660.
// Full 25501 keeps 191 and 469; 26741 reaches the same handler only on a natural
// 95-accuracy hit. Drive the real FSM; record chance samples without forcing.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kFull = 25501, kNatural = 26741;
constexpr int kBasic = 10037, kBoost = 20010, kHp = 4000;
constexpr State kTick = State::BATTLE_ROUND_START, kCast = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr uint64_t kKey = (uint64_t{850} << 32) | 850;
constexpr int kFatigue = static_cast<int>(AbnormalStatusId::Fatigue);

std::array<SeerRobot,2> fixture() {
    const auto caster = scenario::make_pet(1,"850 caster",{kFull,kNatural,kBasic,kBasic,kBasic},220,180,kHp);
    const auto reserve = scenario::make_pet(2,"850 reserve",{kBasic,kBasic,kBasic,kBasic,kBasic},200,180,kHp);
    const auto foe = scenario::make_pet(3,"850 attacker",{kBasic,kBoost,kBasic,kBasic,kBasic},140,170,kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG cursor");
    }
};

EffectFn check_carrier(const BattleContext& ctx,int slot) {
    const auto& move = pet(ctx,kOwner).skills[slot];
    CHECK(move.id == (slot == 0 ? kFull : kNatural) && move.type == SkillType::Attribute && move.power == 0 &&
              move.priority == 0 && move.must_hit == (slot == 0) && move.accuracy == (slot == 0 ? 100 : 95) &&
              move.maxPP == (slot == 0 ? 5 : 10) && move.carryEffects.empty(),"whole real Attribute carrier keeps finite PP and original accuracy");
    CHECK(move.effectBranches().size() == 1 && move.selection_effects().size() == 1 &&
              Skills::is_base_priority_effect(move.selection_effects().front().effect),"only the original HIT branch and base priority");
    if (slot == 1) return check_native(move,850,{3,50}).logic;
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(hit.size(),3,"25501 includes every co-effect in production order");
    const std::array ids{191,469,850};
    const std::array args{std::vector{0,1,4},std::vector{0,1,4,100,7},std::vector{0,1,3,50}};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && !e.args.extra &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e),"native 25501 clause #" << i);
    }
    return hit.back().effect.logic;
}

void check_window(const BattleContext& ctx,int start,EffectFn identity) {
    const auto& nodes = ctx.skills_effects.at(kTick,kOwner);
    const auto it = nodes.find(kKey);
    const bool live = it != nodes.end() && !it->second.isExpired(ctx.roundCount) &&
                      it->second.valid_id_ == ctx.round_effect_valid_id[kOwner];
    CHECK_EQ(live,start >= 0,"one live original ROUND_START node only within the NextRounds window");
    if (start < 0) return;
    const auto& n = it->second;
    const auto& e = *n.getEffect();
    CHECK(nodes.size() == 1 && n.source_id_ == 850 && n.owner() == kOwner && n.scope_ == EffectScope::ON_STAGE &&
              n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.once_ && n.getRegisteredRound() == start &&
              n.getDurationRounds() == 2 && e.id == 850 && e.logic == identity && EffectFactory::is_clone_audited(e) &&
              e.args.owned_int_args == std::vector({kOwner,kFoe,50}) && !e.args.extra,
          "NextRounds preserves two ticks, owner epoch and the original owned tick payload");
}

struct Observe final : ChanceResolver {
    std::vector<ChancePick> picks;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override { throw BinaryChanceMismatch("99312 must never force an outcome"); }
    void record_sample(const ChancePoint& point,int outcome) override { picks.push_back({point,outcome}); }
};

void check_pick(const ChancePick& p,ChanceSiteKind kind,int rule,int subsite,int round,State timing,
                int actor,int target,int percent,int outcome) {
    const auto& c = p.point;
    const std::vector<ChanceOption> options{{1,unsigned(percent)},{0,unsigned(100-percent)}};
    CHECK(c.kind == kind && c.rule_id == rule && c.subsite_id == subsite && c.round == round && c.state == timing &&
              c.actor == actor && c.target == target && c.draw == ChanceDraw::LegacyModulo && !c.range &&
              c.options == options && (kind != ChanceSiteKind::NativeSkill || c.percent == percent) && p.outcome == outcome,
          "natural chance identity/outcome: round=" << round << " rule=" << rule << " subsite=" << subsite
          << " actual timing=" << int(c.state) << " outcome=" << p.outcome);
}

struct Result { int hp_loss,immune,accuracy,roll; bool operator==(const Result&) const = default; };

// -1 means there is no draw at that site; otherwise pin the legacy %100 ticket.
Result attack_round(auto& game,int cast_slot,int accuracy,int rule_ticket,bool swap = false) {
    auto& ctx = game.context();
    const int round = ctx.roundCount, target_slot = swap ? 1 : ctx.on_stage[kOwner];
    const int hp = ctx.seerRobot[kOwner].elfPets[target_slot].hp(), old_hp = pet(ctx,kOwner).hp();
    const auto& atk = pet(ctx,kFoe).skills[0];
    const int atk_pp = atk.pp;
    CHECK(atk.id == kBasic && atk.must_hit && atk.maxPP == 20 && atk.effectBranches().empty(),"original neutral red strike");
    const auto start = ctx.tape_.samples().size();
    const Skills* skill = cast_slot < 0 ? nullptr : &pet(ctx,kOwner).skills[cast_slot];
    const int pp = skill ? skill->pp : -1;
    SbsRng witness(ctx.rng());
    const auto take_turns = [&] {
        submit(game,kOwner,swap ? Action::ChoosePet : skill ? Action::SelectSkill : Action::Skip,swap ? 1 : std::max(cast_slot,0));
        submit(game,kFoe,Action::SelectSkill);
    };
    Observe observed;
    ctx.binary_chance_replay.emplace().weighted_resolver = &observed;
    take_turns();
    const auto count = ctx.binary_chance_replay->classified_draws + ctx.binary_chance_replay->sampled_draws;
    CHECK(!ctx.binary_chance_replay->control_error,"no chance intervention");
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round + 1 && ctx.on_stage[kOwner] == target_slot && atk.pp == atk_pp - 1 &&
              (!skill || skill->pp == pp - 1),"actual target and both finite native PP follow submitted FSM choices");
    if (swap) {
        CHECK_EQ(ctx.seerRobot[kOwner].elfPets[0].hp(),old_hp,"outgoing real caster remains unharmed");
        CHECK_EQ(count_events(ctx,start,[](const auto& e) { return e.type == EventType::EVENT_SWAP && e.actor == kOwner && e.switch_cause == 0; }),
                 1,"real active switch, rather than target index rewrite");
    }
    const bool blocks = rule_ticket >= 0 && rule_ticket < 50;
    const int loss = hp - pet(ctx,kOwner).hp();
    const auto red = [&](EventType type) { return count_events(ctx,start,[&](const auto& e) {
        return e.type == type && e.actor == kFoe && e.target == kOwner && e.amount > 0 && e.damage_kind == int(DamageKind::NORMAL);
    }); };
    const int immune = red(EventType::EVENT_DAMAGE_IMMUNED);
    const int damage = red(EventType::EVENT_TAKE_DAMAGE);
    std::cout << "850 r=" << round << " cast=" << (skill ? skill->id : 0) << " target_slot=" << target_slot
              << " red_loss=" << loss << " immune=" << immune << " observed_sites=" << observed.picks.size() << std::endl;
    CHECK((blocks && loss == 0 && immune == 1 && damage == 0) || (!blocks && loss > 0 && immune == 0 && damage == 1),
          "850 native red outcome: a successful original roll must block the actual attack; misses/expiry/switch must not");
    std::size_t pick = 0;
    CHECK_EQ(observed.picks.size(),std::size_t(accuracy >= 0) + std::size_t(rule_ticket >= 0),"only the original natural dice may run");
    if (accuracy >= 0) {
        CHECK_EQ(witness.next() % 100,accuracy,"95-accuracy DB carrier uses the original natural RNG ticket");
        check_pick(observed.picks[pick++],ChanceSiteKind::Engine,int(EngineChanceRule::Accuracy),0,round,
                   State::BATTLE_FIRST_ON_SKILL_HIT,kOwner,kFoe,95,int(accuracy < 95));
    }
    if (rule_ticket >= 0) {
        CHECK_EQ(witness.next() % 100,rule_ticket,"850 samples the next original natural RNG ticket");
        check_pick(observed.picks[pick],ChanceSiteKind::NativeSkill,850,skill ? 0 : 1,round,
                   skill ? kCast : kTick,kOwner,kOwner,50,int(blocks));
    }
    witness.next(); // genuine red damage variance, sampled before routine red immunity
    CHECK(cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && count == observed.picks.size() + 1,
          "exact RNG cursor and draw count include only natural chance and native variance");
    std::cout << "850 natural accuracy_ticket=" << accuracy << " effect_ticket=" << rule_ticket
              << " cumulative_draws=" << ctx.rng().draw_count() << '\n';
    return {loss,immune,accuracy,rule_ticket};
}

void coeffects(const BattleContext& ctx) {
    int anomaly = 0, reflect = 0;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != 191 || t.source_owner != kOwner || t.target != kOwner || ctx.rule_center_.is_expired(t,ctx.roundCount)) continue;
        anomaly += t.category == RuleCategory::IMMUNE && t.subtype == int(ImmunityType::ANOMALY);
        reflect += t.category == RuleCategory::REFLECT;
    }
    CHECK(anomaly == 1 && reflect == 1,"complete 25501 keeps original 191 immunity and reflection");
}

void live_ticket() {
    // Single-step the real FSM to observe the ticket before round cleanup.
    // This supplemental leg is not used as a clone source.
    Source b(fixture(),5u);
    auto& ctx = b.context();
    const auto check_ticket = [&](int round) {
        const auto full = nlohmann::json::parse(ctx.getFullStateJson());
        int count = 0;
        for (const auto& t : full.at("ruleTickets")) {
            if (t.at("sourceEffectId") != 850) continue;
            ++count;
            CHECK(t.at("category") == int(RuleCategory::IMMUNE) && t.at("subtype") == int(ImmunityType::DAMAGE) &&
                      t.at("scope") == 0 && t.at("rounds") == 1 && t.at("counts") == 0 && !t.at("expired").get<bool>() &&
                      t.at("target") == kOwner && t.at("sourceOwner") == kOwner && t.at("registerRound") == round,
                  "fullstate exposes the exact native one-round red-only ON_STAGE ticket");
        }
        CHECK_EQ(count,1,"850 grants one identified DAMAGE ticket, not PINK or a synthetic shield");
    };
    for (int r : {0,1}) {
        const State timing = r == 0 ? kCast : kTick;
        ctx.debug_step_mode = true;
        submit(b,kOwner,r == 0 ? Action::SelectSkill : Action::Skip);
        submit(b,kFoe,Action::SelectSkill);
        for (int i = 0; i < 32 && ctx.tape_.samples().back().state != int(timing); ++i)
            ctx.m_fsm->run(&ctx);
        CHECK(ctx.roundCount == r && ctx.tape_.samples().back().state == int(timing),"real FSM paused just after native grant");
        check_ticket(r);
        ctx.debug_step_mode = false;
        ctx.m_fsm->run(&ctx);
        fresh_decision(ctx);
    }
}

void test_window(int slot,unsigned seed,int accuracy,int cast_roll,std::array<int,2> round_rolls) {
    Source mother(fixture(),seed), direct(fixture(),seed);
    auto& root = mother.context();
    const auto fn = check_carrier(root,slot);
    const auto first = attack_round(mother,slot,accuracy,cast_roll);
    CHECK(first == attack_round(direct,slot,accuracy,cast_roll),"independent prelude naturally settles identically");
    if (slot == 0) coeffects(root);
    check_window(root,1,fn);
    const Exact parked(root);
    parked.matches(direct.context(),"independent prelude reaches the exact real decision");
    auto fork = mother.clone();
    auto& replay = fork->context();
    check_window(replay,1,fn);
    parked.matches(replay,"exact unchanged clone including the live 850 timed node");
    std::cout << "850 exact clone admitted carrier=" << (slot == 0 ? kFull : kNatural) << std::endl;
    // Targeted MUT insertion point: after exact admission, expire only kKey in replay.
    auto sibling = mother.clone();
    auto& other = sibling->context();
    parked.matches(other,"second exact clone before a legal voluntary switch");
    auto alternate = attack_round(*sibling,-1,-1,-1,true);
    check_window(other,-1,fn);
    const Exact switched(other);
    if (slot == 0) {
        auto fatigue = mother.clone();
        auto& c = fatigue->context();
        coeffects(c);
        const auto begin = c.tape_.samples().size();
        const int pp = pet(c,kFoe).skills[1].pp;
        check_native(pet(c,kFoe).skills[1],4,{0,100,2});
        submit(*fatigue,kOwner,Action::Skip);
        submit(*fatigue,kFoe,Action::SelectSkill,1);
        fresh_decision(c);
        CHECK_EQ(pet(c,kFoe).skills[1].pp,pp - 1,"opponent really used the finite-PP Attribute move");
        CHECK_EQ(count_events(c,begin,[](const auto& e) {
            return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kFatigue;
        }),1,"real opposing Attribute move triggers the preserved 469 watcher on clone");
    }
    for (int round = 1; round <= 3; ++round) {
        const Exact untouched(direct.context());
        const int roll = round <= 2 ? round_rolls[round - 1] : -1;
        const auto actual = attack_round(*fork,-1,-1,roll);
        if (round == 1) CHECK(actual.hp_loss == 0 && alternate.hp_loss > 0,"same source and action, real replacement does not inherit 850");
        untouched.matches(direct.context(),"branch cannot advance independent replay");
        CHECK(actual == attack_round(direct,-1,-1,roll),"independent normal continuation matches HP, red and natural dice");
        Exact(direct.context()).matches(replay,"same-seed continuation matches state, timers, PP, RNG and complete tape");
        parked.matches(root,"siblings never advance original parked source");
        switched.matches(other,"staying never rewrites switched sibling");
        check_window(replay,round == 1 ? 1 : -1,fn);
    }
}

void test_natural_miss() {
    Source missed(fixture(),14u);
    const auto fn = check_carrier(missed.context(),1);
    attack_round(missed,1,98,-1);
    check_window(missed.context(),-1,fn);
    attack_round(missed,-1,-1,-1);
    check_window(missed.context(),-1,fn);
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    live_ticket();
    test_window(0,5u,-1,35,{24,56});
    test_window(1,2u,14,98,{16,44});
    test_natural_miss();
    std::cout << "scenario_99312 PASS" << std::endl;
}
