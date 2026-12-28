// Real 17357 [766:3,200] caps actual ordinary red after a true boost clear.
// A separate genuine 697 comparison preserves the existing credential path.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0,kFoe = 1,kMove = 17357,kBuff = 20065,kBasic = 10037,kPierce = 17703;
constexpr int kCap = 200;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(int attack=1000,bool pierce=false) {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},220,160,6700);
    const auto reserve = scenario::make_pet(2,"audit reserve",{kMove,kBasic,kBasic,kBasic,kBasic},220,160,6700);
    const auto foe = scenario::make_pet(3,"audit attacker",{kBuff,kBasic,pierce ? kPierce : kBasic,kBasic,kBasic},120,attack,8000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"genuine actions advance one legal decision");
}

struct Hit { int raw,red; bool operator==(const Hit&) const = default; };

Hit damage(const BattleContext& ctx,int hp,bool capped) {
    const Hit h{ctx.ws.raw_attack_damage[kFoe],hp-pet(ctx,kOwner).hp()};
    CHECK(h.raw > 0,"genuine red calculation produces a positive pre-CAP amount");
    CHECK_EQ(h.red,capped ? std::min(h.raw,kCap) : h.raw,"766 cloned cap limits genuine incoming red during the original window");
    std::cout << "766: round=" << ctx.roundCount-1 << " cap=" << capped << " raw=" << h.raw << " red=" << h.red << std::endl;
    return h;
}

Hit prepare(Source& game,bool boost) {
    const auto& ctx = game.context();
    const auto& cast = pet(ctx,kOwner).skills[0];
    check_native(cast,766,{3,200});
    CHECK(cast.id == kMove && cast.power == 85 && cast.type == SkillType::Physical && cast.accuracy == 100 && !cast.must_hit &&
              cast.priority == 2 && cast.maxPP == 20 && cast.critical_strike_rate == 0.0f && cast.carryEffects.empty(),
          "real 17357 retains its entire native branch, original natural aim, +2 and finite PP");
    const auto& buff = pet(ctx,kFoe).skills[0];
    check_native(buff,4,{5,100,1});
    const auto rng = cursor(ctx);
    const int buff_pp = buff.pp;
    turn(game,Action::Skip,0,boost ? Action::SelectSkill : Action::Skip);
    CHECK(buff.id == kBuff && buff.must_hit && buff.pp == buff_pp-int(boost) && ctx.ability_levels[kFoe][5] == int(boost) &&
              cursor(ctx) == rng,"actual optional boost preserves the ordinary next damage cursor");
    const int hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp(), pp = cast.pp, foe_pp = pet(ctx,kFoe).skills[1].pp;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,0,Action::SelectSkill,1);
    CHECK(cast.pp == pp-1 && pet(ctx,kFoe).skills[1].pp == foe_pp-1 && pet(ctx,kFoe).hp() < foe_hp &&
              ctx.is_second_mover(kFoe) && ctx.ability_levels[kFoe][5] == 0 && ctx.rng().draw_count() == draws+3,
          "the genuine first cast and opposing real attack both land, paying original PP and three real draws");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.amount == 1;
    }),int(boost),"only a successful real clear enables the actual same-round CAP");
    return damage(ctx,hp,boost);
}

Hit probe(auto& game,bool capped,bool swap=false,bool pierce=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[pierce ? 2 : 1];
    const int hp = swap ? ctx.seerRobot[kOwner].elfPets[1].hp() : pet(ctx,kOwner).hp();
    const int pp = move.pp;
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    CHECK(move.id == (pierce ? kPierce : kBasic) && move.must_hit == !pierce && move.critical_strike_rate == 0.0f &&
              move.penetration_flags.ignore_damage_limit == pierce,"ordinary and real unmodified 697 probes keep their distinct original credential");
    turn(game,swap ? Action::ChoosePet : Action::Skip,1,Action::SelectSkill,pierce ? 2 : 1);
    CHECK(move.pp == pp-1 && ctx.rng().draw_count() == draws+1u+unsigned(pierce) &&
              ctx.ws.attack_credential[kFoe].ignore_damage_limit == pierce,"actual natural probe spends PP and validates its runtime credential without an injection");
    const auto hit = damage(ctx,hp,capped);
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == hit.red;
    }),1,"actual ordinary red event reports the exact settled HP debit");
    if (swap) CHECK(ctx.on_stage[kOwner] == 1,"the different real alternate owner entered its own slot");
    return hit;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": true timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed),plain(fixture(),kSeed),low(fixture(170),kSeed);
    const Hit live = prepare(mother,true), straight = prepare(direct,true), no_cap = prepare(plain,false), below = prepare(low,true);
    CHECK(live == straight && live.raw == no_cap.raw && live.raw > kCap && live.red == kCap &&
              no_cap.red == no_cap.raw && below.red == below.raw && below.raw < kCap,
          "real matched roll changes only red above the cap; low genuine red is unchanged");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent true same-round cap already settled before admission");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"copied decision includes actually realized cap outcome");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Hit switched = probe(*sibling,false,true);
    CHECK(switched.raw > kCap && other.pipeline_valid_id[kOwner] != root.pipeline_valid_id[kOwner],
          "real owner swap invalidates the original stage-bound CAP instead of donating it to a substitute");
    const Exact alternative(other);
    parked.matches(root,"the real alternate roster input did not advance source");
    parked.matches(replay,"the real alternate roster input did not advance replay");
    for (bool active : {true,true,false}) {
        const Exact before(direct.context());
        const Hit result = probe(*fork,active);
        before.matches(direct.context(),"replay does not advance the real independent game");
        CHECK(result == probe(direct,active),"actual incoming red agrees independently through natural expiry");
        if (replay.roundCount == root.roundCount+1) {
            CHECK(result.raw == switched.raw && result.red == kCap && cursor(replay) == cursor(other),
                  "same actual variance after real alternate input: only original on-stage CAP clips the red");
        }
        Exact(direct.context()).matches(replay,"exact paired HP, PP, stages, raw timers, buckets, RNG and tape");
        parked.matches(root,"paired continuation cannot expire original CAP");
        alternative.matches(other,"paired continuation cannot advance the real alternate owner");
    }

    // Stock 697 control only; this scene makes no new admission claim for 697.
    Source piercing(fixture(1000,true),kSeed);
    prepare(piercing,true);
    const Hit passed = probe(piercing,false,false,true);
    CHECK(passed.raw > kCap && passed.red == passed.raw,"actual original 697 credential passes the stock active CAP unchanged");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
