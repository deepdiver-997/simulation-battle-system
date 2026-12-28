// True original 11883 and 14576 double power for actual effective Burn.
// Both real Burn and original live-species/real-immunity virtual Burn apply.
#include "clone_audit_harness.h"
#include <effects/burn_perception.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kSpecial = 11883, kPhysical = 14576, kRealBurn = 30965, kWard = 20012, kBasic = 10037;
constexpr int kBurn = int(AbnormalStatusId::Burn), kTargetHp = 7800, kTick = kTargetHp/8;

std::array<SeerRobot,2> fixture(bool virtual_source=false) {
    const auto own = scenario::make_pet(1,"effective Burn caster",{kSpecial,kPhysical,kRealBurn,kBasic,kBasic},200,220,6600);
    const auto species = scenario::make_pet(kVirtualBurnSourcePetId,"original virtual-Burn species",{kBasic,kBasic,kBasic,kBasic,kBasic},190,200,6200);
    const auto targets = std::array{kWard,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(3,"effective Burn target",targets,140,180,7800);
    const auto reserve = scenario::make_pet(4,"effective Burn replacement",targets,130,180,7800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,virtual_source ? species : empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real chosen actions reach one true next decision");
}

void burn(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    check_native(move,756,{100,kBurn});
    CHECK(move.id == kRealBurn && !move.must_hit && move.accuracy == 95 && move.maxPP == 5,"authentic independent production Burn carrier is intact");
    const int pp = move.pp, round = ctx.roundCount, hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    CHECK(witness.next()%100 < move.accuracy,"true regular Burn-applier lands with natural accuracy");
    witness.next();
    turn(game,Action::SelectSkill,2);
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe,kBurn),round+2,"real native first attack sets original true Burn timer");
    CHECK(ctx.has_active_abnormal_status(kFoe,kBurn) && move.pp == pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"genuine Burn and original use maintain exact PP and natural draws");
    CHECK_EQ(hp-pet(ctx,kFoe).hp(),ctx.ws.raw_attack_damage[kOwner]+kTick,"actual opening red and subsequent original Burn tick are distinct HP losses");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kFoe &&
               e.damage_kind == int(DamageKind::TRUE_DMG) && e.amount == kTick;
    }),1,"real abnormal periodic debit is attributed to its holder, not counted as original red");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kBurn;
    }),1,"the prior Burn comes from an actual engine event, never from seeded synthetic state");
}

void ward(Source& game,bool virtual_source) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,47,{5});
    CHECK(move.id == kWard && move.must_hit && move.maxPP == 30,"full authentic adversary stat-drop immunity skill is intact");
    const auto rng = cursor(ctx);
    turn(game,Action::Skip,0,Action::SelectSkill);
    CHECK(ctx.is_immune(kFoe,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT) &&
              !ctx.has_active_abnormal_status(kFoe,kBurn) && opposing_party_has_alive_yanshou(&ctx,kFoe) == virtual_source &&
              cursor(ctx) == rng,"actual immunity and live benched virtual-Burn species configure genuine query without a raw Burn timer");
}

struct Hit { int accuracy,power,red; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,int slot,bool doubled,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& old_target = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old_target;
    check_native(move,96,{});
    CHECK(move.id == (slot == 0 ? kSpecial : kPhysical) && move.type == (slot == 0 ? SkillType::Special : SkillType::Physical) &&
              move.power == (slot == 0 ? 100 : 110) && !move.must_hit && move.accuracy == (slot == 0 ? 100 : 95) &&
              move.maxPP == (slot == 0 ? 10 : 15) && move.priority == 0 && move.carryEffects.empty(),
          "both true original variants retain finite PP and unforced accuracy without other power effects");
    const int hp = target.hp(), before = old_target.hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100;
    const bool hit = accuracy < move.accuracy;
    if (hit) {
        witness.next();
        if (doubled) witness.next();
    }
    turn(game,Action::SelectSkill,slot,swap ? Action::ChoosePet : Action::Skip,int(swap));
    const int power = ctx.ws.skill_power_view[kOwner].value, red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(power == move.power*(hit && doubled ? 2 : 1) && (red > 0) == hit && move.pp == pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"real native doubled power only on qualifying original hit, including its actual later variance draw");
    const int ticks = count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kFoe &&
               e.damage_kind == int(DamageKind::TRUE_DMG) && e.amount == kTick;
    });
    CHECK_EQ(hp-target.hp(),red+ticks*kTick,"physical HP separates actual normal red and independently attributed abnormal debit");
    CHECK_EQ(ticks,int(doubled),"real effective status also pays its own periodic damage, even on a natural miss");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),int(hit),"actual original live power is used in the real incoming normal red event");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old_target.hp() == before && !ctx.has_active_abnormal_status(kFoe,kBurn),
                    "true replacement clears original real Burn and receives only its own unboosted red");
    std::cout << "96: move=" << move.id << " accuracy=" << accuracy << " power=" << power << " red=" << red << std::endl;
    return {accuracy,power,red};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), virtual_only(fixture(true),1234u), plain(fixture(),1234u),
        switched_before(fixture(),1234u), missed(fixture(true),14u);
    burn(mother);
    burn(direct);
    burn(switched_before);
    const auto first = strike(mother,0,true), ref = strike(direct,0,true), no_burn_target = strike(switched_before,0,false,true);
    CHECK(first == ref && first.accuracy == no_burn_target.accuracy && first.red > no_burn_target.red && first.power == 200,
          "same natural hit contrasts real preexisting Burn with actual healthy replacement and real doubled-power delta");
    ward(virtual_only,true);
    ward(plain,false);
    ward(missed,true);
    const auto virtual_hit = strike(virtual_only,1,true), ordinary = strike(plain,1,false), miss = strike(missed,1,true);
    CHECK(virtual_hit.accuracy == ordinary.accuracy && virtual_hit.power == 220 && ordinary.power == 110 && virtual_hit.red > ordinary.red &&
              !virtual_only.context().has_active_abnormal_status(kFoe,kBurn) && miss.accuracy == 98 && miss.red == 0,
          "true ward and live benched species create the original virtual gate without fake Burn, while genuine natural miss stops it");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"actual original Burn-gated doubled power and real red reach the same next decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.skill_power_view[kOwner].value,first.power,"96 clone retains the actual doubled power used on the real hit");
    parked.matches(replay,"successful clone retains actual doubled workspace, red history, PP, tape and RNG");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    strike(*sibling,1,false,true);
    const Exact alternate(other);
    for (bool active : {false,true}) {
        const Exact before(direct.context());
        CHECK(replay.has_active_abnormal_status(kFoe,kBurn) == active,"remaining legal decision reflects true expiry or new independent Burn");
        const auto next = strike(*fork,1,active);
        before.matches(direct.context(),"actual cloned conditional power does not advance straight play");
        const auto control = strike(direct,1,active);
        CHECK(next == control,"matched real Burn-gated or normal attack reproduces exact actual red and natural sequence");
        if (!active) {
            burn(*fork);
            burn(direct);
        }
        Exact(direct.context()).matches(replay,"real HP, PP, levels, raw timers, buckets, RNG and tape reproduce");
        parked.matches(root,"copied continuation cannot alter original doubled-power outcome");
        alternate.matches(other,"genuine switched target combat remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
