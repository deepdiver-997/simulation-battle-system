// Real 38001 [1347:0] reverses true positive stages and applies Paralysis.
// Genuine Mist blocks reversal but not the original fallback boost clear.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 38001, kMist = 20012, kBoost = 20065, kBasic = 10037;
constexpr int kParalysis = int(AbnormalStatusId::Paralysis);
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,140,5500);
    const auto foe = scenario::make_pet(2,"audit target",{kBoost,kMist,kBasic,kBasic,kBasic},100,140,6500);
    const auto reserve = scenario::make_pet(3,"audit target reserve",{kBoost,kMist,kBasic,kBasic,kBasic},100,140,6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int timer(const BattleContext& ctx) { return ctx.get_abnormal_status_end_round(kFoe,kParalysis); }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual selections complete one full round");
}

void status_setup(auto& game,bool boost,bool ward) {
    const auto& ctx = game.context();
    const auto rng = cursor(ctx);
    const auto& boost_move = pet(ctx,kFoe).skills[0];
    const auto& mist = pet(ctx,kFoe).skills[1];
    check_native(boost_move,4,{5,100,1});
    check_native(mist,47,{5});
    const int boost_pp = boost_move.pp,mist_pp = mist.pp;
    CHECK(boost_move.id == kBoost && mist.id == kMist && boost_move.must_hit && mist.must_hit,
          "actual stage and immunity setup moves preserve native must-hit and PP");
    turn(game,Action::Skip,0,boost ? Action::SelectSkill : Action::Skip);
    turn(game,Action::Skip,0,ward ? Action::SelectSkill : Action::Skip,1);
    CHECK(ctx.ability_levels[kFoe][5] == int(boost) && boost_move.pp == boost_pp-int(boost) && mist.pp == mist_pp-int(ward) &&
              cursor(ctx) == rng && ctx.is_immune(kFoe,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT) == ward,
          "the actual setup creates only the specified real stage and Mist ward, with no RNG draw");
}

struct Result { int accuracy,red,end; bool operator==(const Result&) const = default; };

Result cast(auto& game,bool boosted,bool warded) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,1347,{kParalysis});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 85 && move.accuracy == 97 && !move.must_hit &&
              move.priority == 3 && move.maxPP == 20 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),
          "the complete original 38001 retains its natural aim, priority and finite PP");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    const bool reversed = boosted && !warded;
    CHECK(ctx.ability_levels[kFoe][5] == int(boosted) && timer(ctx) == 0,"the actual target starts with the intended real conditions");
    turn(game,Action::SelectSkill,0,Action::Skip);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(red > 0 && move.pp == pp-1 && ctx.rng().draw_count() == draws+2 && !ctx.is_second_mover(kOwner),
          "real unforced hit from native +3 costs PP and exactly the original accuracy and variance draws");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kParalysis;
    }),int(reversed),"only genuine successful reversal emits native Paralysis");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.amount == 1;
    }),int(boosted && warded),"a genuine Mist-blocked reversal still routes to the original successful boost clear");
    const int accuracy = ctx.ability_levels[kFoe][5], end = timer(ctx);
    CHECK(accuracy == (reversed ? -1 : 0) && end == (reversed ? round+2 : 0),
          "real reverse produces -1 and raw status; fallback actually clears to zero without status");
    std::cout << "1347: Mist=" << warded << " boost=" << boosted << " stage=" << accuracy << " red=" << red << " end=" << end << std::endl;
    return {accuracy,red,end};
}

void attack_probe(auto& game,bool controlled) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[2];
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    CHECK(move.id == kBasic && move.must_hit,"actual normal attack would execute without native Paralysis");
    turn(game,Action::Skip,0,Action::SelectSkill,2);
    CHECK(move.pp == pp-int(!controlled) && (controlled ? pet(ctx,kOwner).hp() == hp : pet(ctx,kOwner).hp() < hp),
          "1347 copied real Paralysis prevents actual red and PP spend during the active turn");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && cursor(ctx) == rng,label << ": actual raw timers and RNG draws");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed),mist(fixture(),kSeed),no_boost(fixture(),kSeed);
    status_setup(mother,true,false);
    status_setup(direct,true,false);
    status_setup(mist,true,true);
    status_setup(no_boost,false,false);
    const auto opening = cast(mother,true,false), straight = cast(direct,true,false), cleared = cast(mist,true,true), none = cast(no_boost,false,false);
    CHECK(opening == straight && opening.red == cleared.red && cleared == none && cursor(mother.context()) == cursor(mist.context()),
          "same real variance and landed red, but only genuine nonwarded positive stage reverses and applies status");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"real independent reversal and status produce the same next legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(replay.ability_levels[kFoe][5] == -1 && timer(replay) == opening.end,"actual reversed level and raw Paralysis timer are copied");
    parked.matches(replay,"both actual outcomes survive before any replay action");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::Skip,0,Action::ChoosePet,1);
    attack_probe(*sibling,false);
    CHECK(other.on_stage[kFoe] == 1 && other.ability_levels[kFoe][5] == 0 && timer(other) == 0,
          "real substitute attacks without inheriting the original reversal or Paralysis");
    const Exact switched(other);
    parked.matches(root,"actual switch leaves original target parked");
    parked.matches(replay,"actual switch leaves replay parked");
    for (bool controlled : {true,false}) {
        const Exact before(direct.context());
        attack_probe(*fork,controlled);
        before.matches(direct.context(),"replay attack checks did not advance independent play");
        attack_probe(direct,controlled);
        Exact(direct.context()).matches(replay,"identical real action outcome through expiry, HP, PP, stages, raw timers, buckets, RNG and tape");
        parked.matches(root,"paired continuation leaves original effect intact");
        switched.matches(other,"paired continuation leaves alternate real target intact");
    }
    CHECK(timer(replay) == 0 && replay.ability_levels[kFoe][5] == -1,"raw timer naturally clears, separately from the genuine reversed stage");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
