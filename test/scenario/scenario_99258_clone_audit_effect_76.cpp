// True 36193 applies the original recurring fixed 300 at round reduction.
// True 11623 separates its 10% persistent flag from the original red attack.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 36193, kChance = 11623, kBasic = 10037, kWard = 21509, kLate = 10099;
constexpr int kRounds = 5, kTick = 300, kFoeMax = 6800;
constexpr State kTiming = State::BATTLE_ROUND_REDUCTION_ALL_ROUND_MINUS;

std::array<SeerRobot,2> fixture() {
    const auto caster = std::array{kMove,kChance,kBasic,kLate,kBasic};
    const auto target = std::array{kBasic,kWard,kBasic,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"fixed pulse caster",caster,200,220,6200);
    const auto own_reserve = scenario::make_pet(2,"fixed pulse caster reserve",caster,190,200,6200);
    const auto foe = scenario::make_pet(3,"fixed pulse target",target,140,180,6800);
    const auto foe_reserve = scenario::make_pet(4,"fixed pulse target reserve",target,130,180,7200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,own_reserve,empty,empty,empty,empty}),SeerRobot({foe,foe_reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* live(const BattleContext& ctx) {
    for (const auto& [key,n] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (n.source_id_ == 76 && n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount)) return &n;
    }
    return nullptr;
}

void shape(const BattleContext& ctx,int start,int rounds,int value,int slot) {
    const auto* n = live(ctx);
    CHECK(n && n->getRegisteredRound() == start && n->getDurationRounds() == rounds && n->getTriggerState() == kTiming &&
              n->owner() == kOwner && n->scope_ == EffectScope::ON_STAGE && !n->once_,"the actual original caster window retains owner, scope, timing, epoch and lifetime");
    const auto& cast = pet(ctx,kOwner).skills[slot].effectBranches().at(SkillExecResult::HIT).front().effect;
    const auto& e = *n->getEffect();
    CHECK((e.id == 76 && e.logic == cast.logic && e.args.owned_int_args == std::vector{kOwner,kFoe,value} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3} &&
           EffectFactory::is_clone_audited(e) && !e.args.extra),"the genuine original fixed tick owns its amount, target, and audited identity");
}

void ledger(const BattleContext& ctx,std::size_t from,int fixed,bool blocked) {
    int seen = 0;
    for (std::size_t i=from; i<ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.target != kFoe || e.damage_kind != int(DamageKind::FIXED) ||
                (e.type != EventType::EVENT_TAKE_DAMAGE && e.type != EventType::EVENT_DAMAGE_IMMUNED)) continue;
            CHECK(e.amount == fixed && sample.state == int(kTiming) &&
                      e.type == (blocked ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE),
                  "actual fixed pulse or genuine fixed immunity is separate from red at original round reduction");
            ++seen;
        }
    }
    CHECK_EQ(seen,int(fixed > 0),"one original fixed pulse per qualifying iteration and none outside it");
}

int pulse(auto& game,int expected,Action own=Action::Skip,int slot=0,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const auto& old_target = pet(ctx,kFoe);
    const auto& target = foe == Action::ChoosePet ? ctx.seerRobot[kFoe].elfPets[foe_slot] : old_target;
    const auto& selected = pet(ctx,kOwner).skills[slot];
    const int round = ctx.roundCount, hp = target.hp(), old_hp = old_target.hp(), pp = selected.pp;
    const int epoch = ctx.round_effect_valid_id[kOwner], ward_pp = old_target.skills[1].pp;
    const bool blocked = foe == Action::SelectSkill;
    if (blocked) {
        check_native(old_target.skills[1],170,{8});
        CHECK(own == Action::SelectSkill && selected.id == kLate && selected.priority == -1 && !selected.must_hit,
              "genuine negative-priority attack ensures the defender actually uses its first-mover ward");
    }
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    const int healed = blocked ? std::min(kFoeMax-hp,kFoeMax/8) : 0;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    const int red = own == Action::SelectSkill && !blocked ? ctx.ws.raw_attack_damage[kOwner] : 0;
    CHECK_EQ(hp+healed-target.hp()-red,blocked ? 0 : expected,"76 cloned original recurring fixed node debits the actual target at round reduction");
    CHECK(ctx.roundCount == round+1 && selected.pp == pp-int(own == Action::SelectSkill) &&
              old_target.skills[1].pp == ward_pp-int(blocked) &&
              ctx.rng().draw_count() == draws+int(own == Action::SelectSkill)+int(blocked),
          "true choices and finite PP remain independent of deterministic periodic fixed damage");
    if (blocked) CHECK(ctx.is_second_mover(kOwner) && ctx.ws.last_heal_amount[kFoe] == healed && healed > 0,
                       "true first-mover ward heals the actual wound before blocking distinct red and fixed segments");
    if (foe == Action::ChoosePet) CHECK(ctx.on_stage[kFoe] == foe_slot && old_target.hp() == old_hp && ctx.round_effect_valid_id[kOwner] == epoch,
                                        "real opposing replacement picks up the existing pulse, not the old target");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && ctx.round_effect_valid_id[kOwner] != epoch && !live(ctx),
                                        "real caster replacement invalidates its original recurring node before payment");
    ledger(ctx,from,expected,blocked);
    std::cout << "76: round=" << round << " target slot=" << ctx.on_stage[kFoe] << " red=" << red
              << " fixed=" << (blocked ? 0 : expected) << " immune=" << blocked << std::endl;
    return red;
}

int cast(Source& game,int slot,int accuracy,int odds) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) check_native(move,76,{100,kRounds,kTick});
    else check_native(move,76,{10,3,30});
    CHECK(move.id == (slot == 0 ? kMove : kChance) && move.type == (slot == 0 ? SkillType::Physical : SkillType::Special) &&
              move.power == (slot == 0 ? 150 : 130) && !move.must_hit && move.accuracy == 95 && move.priority == 0 &&
              move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),"both real original dot carriers retain original red, priority, probability and PP");
    const int start = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    CHECK_EQ(witness.next()%100,accuracy,"natural original accuracy ticket");
    const bool hits = accuracy < move.accuracy;
    if (hits) {
        if (slot == 1) CHECK_EQ(witness.next()%100,odds,"real chance uses a separate original draw at skill effect");
        witness.next();
    }
    const int fixed = !hits ? 0 : slot == 0 ? kTick : odds < 10 ? 30 : 0;
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK((red > 0) == hits && hp-pet(ctx,kFoe).hp() == red+fixed && move.pp == pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual original attack and first true pulse coexist with finite PP and untouched RNG");
    ledger(ctx,from,fixed,false);
    if (fixed) shape(ctx,start,slot == 0 ? kRounds : 3,fixed,slot);
    else CHECK(!live(ctx),"natural miss or separate failed chance does not leave a recurring fixed window");
    return start;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), chosen(fixture(),65u), failed(fixture(),1234u), missed(fixture(),14u);
    const int start = cast(mother,0,38,-1);
    CHECK_EQ(cast(direct,0,38,-1),start,"two genuine casts apply real first pulse at the same round");
    cast(chosen,1,55,9);
    cast(failed,1,38,52);
    cast(missed,1,98,-1);
    pulse(chosen,30);
    pulse(failed,0);
    pulse(missed,0);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"two real initial red and fixed pulses reach identical decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,start,kRounds,kTick,0);
    parked.matches(replay,"the original genuine damage and pending round-reduction node survive clone");
    auto target = mother.clone();
    const auto& other = target->context();
    pulse(*target,kTick,Action::Skip,0,Action::ChoosePet,1);
    const Exact alternate(other);
    auto caster = mother.clone();
    const auto& changed = caster->context();
    pulse(*caster,0,Action::ChoosePet,1);
    const Exact cancelled(changed);
    for (int i=1; i<=kRounds; ++i) {
        const int fixed = i < kRounds ? kTick : 0;
        const bool activate_ward = i == 2;
        const auto own = i == 3 || activate_ward ? Action::SelectSkill : Action::Skip;
        const int slot = activate_ward ? 3 : 2;
        const Exact before(direct.context());
        const auto act = pulse(*fork,fixed,own,slot,activate_ward ? Action::SelectSkill : Action::Skip,int(activate_ward));
        if (i == 3) CHECK(act > 0,"actual follow-up finite-PP red attack remains separate from the fixed pulse");
        if (i == 4) CHECK(!live(replay),"at the original exclusive next-decision deadline this pulse can no longer recur");
        before.matches(direct.context(),"real copied pulses cannot advance the independent target");
        pulse(direct,fixed,own,slot,activate_ward ? Action::SelectSkill : Action::Skip,int(activate_ward));
        Exact(direct.context()).matches(replay,"actual HP, finite PP, grades, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"actual retry or expiry cannot advance original pending pulse");
        alternate.matches(other,"true different opposing target stays isolated");
        cancelled.matches(changed,"true caster replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
