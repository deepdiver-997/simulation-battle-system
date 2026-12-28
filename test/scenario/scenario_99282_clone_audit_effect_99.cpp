// Complete 20845 and 15961 declare real Confusion after their original natural hit.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kConfusion = int(AbnormalStatusId::Confusion);
constexpr int kAttribute = 20845, kSpecial = 15961, kReply = 10099, kFirst = 10037;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"Confusion caster",{kAttribute,kSpecial,kFirst,kFirst,kFirst},150,220,6800);
    const auto moves = std::array{kFirst,kReply,kFirst,kFirst,kFirst};
    const auto foe = scenario::make_pet(2,"Confusion target",moves,250,180,7600);
    const auto reserve = scenario::make_pet(2,"healthy actual replacement",moves,250,180,7600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int timer(const BattleContext& ctx) { return ctx.get_abnormal_status_end_round(kFoe,kConfusion); }

void open(Source& game,int index,bool foe_strikes,int expected_accuracy,int expected_gate) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[index];
    const auto& first = pet(ctx,kFoe).skills[0];
    const int chance = index == 0 ? 100 : 50;
    check_native(move,99,{chance});
    CHECK(move.id == (index == 0 ? kAttribute : kSpecial) && move.type == (index == 0 ? SkillType::Attribute : SkillType::Special) &&
              move.accuracy == (index == 0 ? 60 : 95) && move.power == (index == 0 ? 0 : 120) &&
              move.maxPP == (index == 0 ? 10 : 15) && !move.must_hit && move.priority == 0 && move.carryEffects.empty() &&
              first.id == kFirst && first.must_hit,"true full carriers and ordering strike retain original flags and finite PP");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp, opp_pp = first.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (foe_strikes) witness.next();
    const int accuracy = witness.next()%100;
    const bool hit = accuracy < move.accuracy;
    const int gate = hit && chance < 100 ? witness.next()%100 : -1;
    if (hit && index != 0) witness.next();
    const bool landed = hit && (chance == 100 || gate < chance);
    // The owner is slower, so an already executed earlier foe has no action-start tick after the cast.
    submit(game,kOwner,Action::SelectSkill,index);
    submit(game,kFoe,foe_strikes ? Action::SelectSkill : Action::Skip,0);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(accuracy == expected_accuracy && gate == expected_gate && ctx.roundCount == round+1 && move.pp == pp-1 &&
              first.pp == opp_pp-int(foe_strikes) && (red > 0) == (hit && index != 0) && hp-pet(ctx,kFoe).hp() == red &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "true opening hit, probability, HP and finite PP use the exact original RNG schedule");
    CHECK(ctx.has_active_abnormal_status(kFoe,kConfusion) == landed && (!landed || timer(ctx) == round+2),
          "the original two-round Confusion is real only after natural hit and successful gate");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kConfusion;
    }),int(landed),"the authentic Confusion status has its real originating event");
}

struct Answer { int periodic,accuracy,red; bool operator==(const Answer&) const = default; };

Answer reply(auto& game,bool active) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[1];
    CHECK(move.id == kReply && move.effectBranches().empty() && !move.must_hit && move.accuracy == 100 && move.maxPP == 30 &&
              ctx.has_active_abnormal_status(kFoe,kConfusion) == active,"real vulnerable attack and original live Confusion gate are intact");
    const int round = ctx.roundCount, pp = move.pp, hp = pet(ctx,kOwner).hp(), self_hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int periodic = active ? witness.next()%100 : -1;
    const bool debit = active && periodic < 5;
    const int accuracy = witness.next()%100;
    const bool hit = accuracy < (active ? 20 : 100);
    if (hit) witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kFoe];
    CHECK(ctx.roundCount == round+1 && move.pp == pp-1 && (red > 0) == hit && hp-pet(ctx,kOwner).hp() == red &&
              self_hp-pet(ctx,kFoe).hp() == (debit ? 50 : 0) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "99 cloned Confusion changes the real hit threshold and exact periodic draw schedule");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kFoe &&
               e.damage_kind == int(DamageKind::FIXED) && e.amount == 50;
    }),int(debit),"separately attributed real Confusion fixed damage is not enemy red damage");
    std::cout << "99: periodic=" << periodic << " accuracy=" << accuracy << " red=" << red << std::endl;
    return {periodic,accuracy,red};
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
    Source mother(fixture(),8u), direct(fixture(),8u), proc(fixture(),65u), rejected(fixture(),1234u), missed(fixture(),14u);
    open(mother,0,true,45,-1);
    open(direct,0,true,45,-1);
    open(proc,1,false,55,9);
    open(rejected,1,false,38,52);
    open(missed,0,false,98,-1);
    const auto& root = mother.context();
    const int end = timer(root);
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual later Attribute hit applies exact Confusion state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(timer(replay),end,"99 clone retains the authentic raw Confusion expiry");
    parked.matches(replay,"real cloned Confusion preserves HP, PP, timers, RNG and tape");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::Skip);
    submit(*sibling,kFoe,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && !other.has_active_abnormal_status(kFoe,kConfusion) && cursor(other) == cursor(root),
          "true replacement loses the old target's native anomaly without rolling it");
    const auto ordinary = reply(*sibling,false);
    CHECK(ordinary.periodic == -1 && ordinary.accuracy == 2 && ordinary.red > 0,
          "genuine healthy replacement spends the original next draw on accuracy instead of periodic damage");
    const Exact alternate(other);
    for (bool active : {true,false}) {
        const Exact before(direct.context());
        const auto actual = reply(*fork,active);
        if (active) CHECK(actual.accuracy >= 20 && actual.red == 0,"actual live Confusion makes the qualifying natural ticket miss");
        else CHECK(actual.red > 0 && actual.periodic == -1,"normal accuracy and ordinary RNG resume after actual expiry");
        before.matches(direct.context(),"real copied response cannot advance direct opponent");
        const auto expected = reply(direct,active);
        CHECK(actual == expected,"true same-seed independent response has identical accurate outcome");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, buckets, RNG and full tape match");
        parked.matches(root,"real copied miss and expiry cannot affect the parked original");
        alternate.matches(other,"true choice of a healthy replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
