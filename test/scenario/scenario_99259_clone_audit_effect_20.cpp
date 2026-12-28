// Real 37711 and 38469 distinguish the cast's red and self-Fatigue. Full
// 20263 keeps its native healing even when real 20050 blocks the self-status.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kLong = 37711, kChance = 38469, kHeal = 20263, kBasic = 10037, kWard = 20050;
constexpr int kFatigue = int(AbnormalStatusId::Fatigue), kMax = 6600;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kLong,kChance,kHeal,kBasic,kWard};
    const auto owner = scenario::make_pet(1,"self-fatigue caster",moves,200,220,kMax);
    const auto reserve = scenario::make_pet(2,"self-fatigue reserve",moves,190,210,kMax);
    const auto foe = scenario::make_pet(3,"self-fatigue target",{kBasic,kBasic,kBasic,kBasic,kBasic},140,180,7300);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx) { return ctx.abnormal_status_end_round[kOwner][kFatigue]; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual submitted actions advance one legal decision");
}

void outcome(const BattleContext& ctx,std::size_t from,bool applied,bool immune) {
    for (auto kind : {EventType::EVENT_ANOMALY_APPLIED,EventType::EVENT_ANOMALY_IMMUNED}) {
        CHECK_EQ(count_events(ctx,from,[kind](const auto& e) {
            return e.type == kind && e.actor == kOwner && e.target == kOwner && e.amount == kFatigue;
        }),int(kind == EventType::EVENT_ANOMALY_APPLIED ? applied : immune),"actual self-Fatigue is only cast on the user, and true immunity has a distinct event");
    }
}

int attack(Source& game,int slot,int accuracy,int chance) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int duration = slot == 0 ? 2 : 1;
    check_native(move,20,{slot == 0 ? 100 : 50,duration});
    CHECK(move.id == (slot == 0 ? kLong : kChance) && move.type == SkillType::Physical && move.power == (slot == 0 ? 240 : 150) &&
              !move.must_hit && move.accuracy == (slot == 0 ? 95 : 97) && move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(),
          "both complete actual carriers keep their native power, accuracy, finite PP and independent status percentage");
    const int pp = move.pp, round = ctx.roundCount, hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    CHECK_EQ(witness.next()%100,accuracy,"genuine natural accuracy ticket");
    const bool hits = accuracy < move.accuracy;
    if (hits) {
        if (slot == 1) CHECK_EQ(witness.next()%100,chance,"genuine independent self-Fatigue chance ticket");
        witness.next();
    }
    const bool applied = hits && (slot == 0 || chance < 50);
    turn(game,Action::SelectSkill,slot);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(hp-pet(ctx,kFoe).hp() == red && (red > 0) == hits && move.pp == pp-1 &&
              raw(ctx) == (applied ? round+duration+1 : 0) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "real carrier keeps normal red and finite PP, while its independent self-Fatigue retains the original lifetime adjustment");
    outcome(ctx,from,applied,false);
    std::cout << "20: move=" << move.id << " accuracy=" << accuracy << " chance=" << chance << " red=" << red << " fatigue end=" << raw(ctx) << std::endl;
    return raw(ctx);
}

int restore(Source& game,bool immune) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {43,20};
    const std::array args {std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,100,1}};
    CHECK(move.id == kHeal && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100 && move.priority == 0 &&
              move.maxPP == 20 && move.carryEffects.empty() && hit.size() == ids.size(),"complete real recovery carrier retains both native effects and PP");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && !Skills::is_parsed_unit_effect(e),"original recovery and Fatigue clauses keep order and untouched arguments");
    }
    if (immune) {
        check_native(pet(ctx,kOwner).skills[4],48,{5});
        turn(game,Action::SelectSkill,4);
    }
    turn(game,Action::Skip,0,Action::SelectSkill);
    const int healed = kMax-pet(ctx,kOwner).hp(), round = ctx.roundCount, pp = move.pp;
    const auto rng = cursor(ctx);
    const auto from = ctx.tape_.samples().size();
    CHECK(healed > 0 && healed == ctx.ws.raw_attack_damage[kFoe],"actual opposing attack creates a non-default genuine wound before full recovery");
    turn(game,Action::SelectSkill,2);
    CHECK(pet(ctx,kOwner).hp() == kMax && ctx.ws.last_heal_amount[kOwner] == healed && move.pp == pp-1 &&
              raw(ctx) == (immune ? 0 : round+2) && cursor(ctx) == rng,"original real complete recovery keeps the exact heal and PP regardless of true self-Fatigue immunity");
    outcome(ctx,from,!immune,immune);
    return healed;
}

void swing(auto& game,bool blocked) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[3];
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,3);
    CHECK_EQ(move.pp,pp-int(!blocked),"20 cloned actual self-Fatigue prevents the real attack and finite PP use");
    CHECK((pet(ctx,kFoe).hp() == hp) == blocked && ctx.rng().draw_count() == draws+int(!blocked),"true self-Fatigue is distinct from original normal red variance");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), chance_hit(fixture(),65u), chance_fail(fixture(),1234u),
        miss(fixture(),14u), healed(fixture(),1234u), protected_heal(fixture(),1234u);
    const int end = attack(mother,0,38,-1);
    CHECK(end == 3 && attack(direct,0,38,-1) == end,"the two complete carriers generate real two future Fatigue rounds");
    CHECK(attack(chance_hit,1,55,9) == 2 && attack(chance_fail,1,38,52) == 0 && attack(miss,1,98,-1) == 0,
          "real 50 percent proc or non-proc is distinct from the original natural accuracy miss");
    CHECK_EQ(restore(healed,false),restore(protected_heal,true),"the actual original restoration amount is independent of the real Ancient ward");
    swing(healed,true);
    swing(protected_heal,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"the complete attack and self-Fatigue reach the same original decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(raw(replay),end,"20 clone retains the real raw self-Fatigue expiry");
    parked.matches(replay,"actual full red and non-default explicit self-Fatigue survive legal clone");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1);
    CHECK(other.on_stage[kOwner] == 1 && raw(other) == 0 && other.seerRobot[kOwner].elfPets[0].skills[0].pp == pet(root,kOwner).skills[0].pp,
          "real stage change clears the self-Fatigue without refunding the first cast");
    swing(*sibling,false);
    const Exact alternate(other);
    for (bool blocked : {true,true,false}) {
        const Exact before(direct.context());
        swing(*fork,blocked);
        before.matches(direct.context(),"matched real combat copy cannot advance independent control");
        swing(direct,blocked);
        CHECK(replay.has_active_abnormal_status(kOwner,kFatigue) == (replay.roundCount < end),"original Fatigue expires at its actual exclusive deadline");
        Exact(direct.context()).matches(replay,"true continued HP, finite PP, levels, timing buckets, raw timers, RNG and tape match");
        parked.matches(root,"real Fatigue continuation remains isolated from mother's legal decision");
        alternate.matches(other,"genuine reserve red remains on only the alternate branch");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
