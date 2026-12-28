// K517 · T9060–T9069：145，单二进制，真实BattleFsm，两条完整纯链12666/15086。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets ，双表1参，实载[145]/[3]。
// 非官局实测：需命中、盾全挡仍回复，沿已有普通HIT→SKILL_EFFECT建模；不是官方裁决。
// 〔源: src/entities/skills.cpp:193-195〕 〔源: src/entities/skills.cpp:290-292〕
// 有效中毒=Poison精确槽，真实1回合到期由FSM跨回合产生，不手造过期槽；另测K6视图。
// 〔源: src/fsm/battleContext.cpp:1000-1019〕 〔源: src/effects/core_api.cpp:166-192〕
// 分数helper→正式heal_amount：最大HP整除→修正整除→钳满；查覆盖时点封回血。
// 〔源: resources/moves_lib/common.h:318-327〕
// 〔源: src/primitives/battle_primitives.cpp:1486-1506〕
// 〔源: src/primitives/battle_primitives.cpp:1513-1532〕
// 参数边界只用正式EffectParamOverride及真实学技宠物，不写库，不直调被测效果。
// 〔源: src/entities/skills.cpp:385-407〕
// 失效测普通miss/封技/仅效果失效/全无效/控制/未选择；不改内核路由。
// 〔源: src/entities/skills.cpp:1093-1105〕

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <entities/pet_factory.h>
#include <nlohmann/json.hpp>
#include <plugin/core_api.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Action=BattleFsm::ActionType;
using Json=nlohmann::json;
constexpr int kHP=6001;
ElfPet pet(int move,int speed,int hp,int denom=-999) {
    auto p=make_pet(1,"K517",{move,10004,10004,10004,10004},speed,80,hp);
    if (denom!=-999) {
        const auto m=official_data::OfficialDataStore::instance().repository().load_monster(move==12666?1136:2092);
        REQUIRE(m.has_value());
        p.skills[0]=Skills(move,*m,std::vector<EffectParamOverride>{{move,145,0,denom}});
    }
    for (auto& s:p.skills) { s.must_hit=true; s.accuracy=100; s.critical_strike_rate=0; s.pp=100; }
    return p;
}
struct Fight {
    int owner;
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    Fight(int side=0,bool first=true,int move=12666,int denom=-999,bool mirror=false):owner(side) {
        auto p=pet(move,first?10000:10,kHP,denom);
        auto q=pet(mirror?15086:10004,first?10:10000,9001);
        p.hp()=1001; if (mirror) q.hp()=2001;
        b=std::make_unique<ScenarioBattle>(make_party(side==0?p:q),make_party(side==0?q:p));
        b->start(); ctx().event_center_.set_delivery_sink(&events);
    }
    BattleContext& ctx() { return b->ctx(); }
};
void reach(Fight& f,State target) {
    for (int n=0;n<100 && f.b->state()!=target && f.b->state()!=State::FINISHED;++n) f.b->step();
    CHECK(f.b->state()==target,"bounded real FSM reaches requested state");
}
void choose(Fight& f,int slot=0,int other=1) {
    f.events.clear(); f.ctx().debug_step_mode=true;
    const std::array<int,2> slots=f.owner==0?std::array<int,2>{slot,other}:std::array<int,2>{other,slot};
    for (int side:{0,1}) f.b->submit_operation(side,slots[side]<0?Action::NONE:Action::SELECT_SKILL,std::max(0,slots[side]));
    f.ctx().debug_step_mode=false;
}
State own_state(Fight& f) {
    return f.ctx().is_second_mover(f.owner)?State::BATTLE_SECOND_SKILL_EFFECT:State::BATTLE_FIRST_SKILL_EFFECT;
}
void before(Fight& f) {
    reach(f,State::BATTLE_FIRST_MOVE_RIGHT); f.b->step(); reach(f,own_state(f)); f.events.clear();
}
void finish(Fight& f) {
    const int round=f.ctx().roundCount; f.b->drive();
    CHECK_EQ(f.ctx().roundCount,round+1,"one bounded real round finishes");
}
void anomaly(Fight& f,int side,int code=1,int rounds=8) {
    REQUIRE(apply_anomaly_raw(&f.ctx(),side,code,rounds,side)==ApplyAnomalyResult::SUCCESS);
    CHECK(f.ctx().has_active_abnormal_status(side,code),"formal anomaly installed");
}
int heals(Fight& f,int side) {
    int n=0; for (const auto& e:f.events) if (e.type==EventType::EVENT_HEAL_RESTORED && e.target==side) ++n;
    return n;
}
int heal_total(Fight& f,int side) {
    int n=0; for (const auto& e:f.events) if (e.type==EventType::EVENT_HEAL_RESTORED && e.target==side) n+=e.amount;
    return n;
}
void effect(Fight& f,int amount) {
    const int hp=f.b->pet(f.owner).hp(),foe=f.b->pet(1-f.owner).hp();
    f.b->step();
    CHECK_EQ(f.b->pet(f.owner).hp(),hp+amount,"exact actual owner recovery at own SKILL_EFFECT");
    CHECK_EQ(f.b->pet(1-f.owner).hp(),foe,"effect does not heal or damage opponent");
    CHECK_EQ(heals(f,f.owner),amount>0?1:0,"one formal heal event iff actual gain positive");
    CHECK_EQ(heal_total(f,f.owner),amount,"formal heal event records actual amount");
    if (amount>0) {
        CHECK_EQ(f.ctx().ws.last_heal_amount[f.owner],amount,"formal last-heal ledger");
        for (const auto& e:f.events) if (e.type==EventType::EVENT_HEAL_RESTORED)
            CHECK_EQ(e.state,static_cast<int>(own_state(f)),"heal at correct mirrored skill-effect state");
    }
}
void no_resident(Fight& f) {
    const auto full=Json::parse(f.b->dump());
    for (const auto& bucket:full.at("skillEffects")) for (const auto& e:bucket.at("effects"))
        CHECK(e.at("effectId")!=145 || e.at("actionOneShot")==true || e.at("isExpired")==true,
              "145 has no persistent action window");
    for (const auto& t:full.at("ruleTickets")) CHECK(t.at("sourceEffectId")!=145,"145 grants no rule ticket");
    CHECK(f.ctx().plugin_storage.empty(),"145 creates no private storage");
}
void t9060() {
    auto& repo=official_data::OfficialDataStore::instance().repository();
    for (int move:{12666,15086}) {
        const auto chain=repo.load_skill_effects(move);
        CHECK_EQ(chain.size(),1u,"full real carrier has one effect only");
        CHECK_EQ(chain[0].effect_id,145,"complete chain is145");
        CHECK(chain[0].args==std::vector<int>{3},"single real parameter3, no residual");
        for (int side:{0,1}) for (bool first:{false,true}) {
            Fight f(side,first,move); anomaly(f,1-side); choose(f); before(f);
            CHECK_EQ(f.ctx().is_second_mover(side),!first,"real speed gives both move orders");
            CHECK_EQ(heals(f,side),0,"no pre-application before SKILL_EFFECT");
            effect(f,2000); finish(f); CHECK_EQ(heals(f,side),1,"one heal per real use"); no_resident(f);
        }
    }
}
void t9061() {
    for (int side:{0,1}) for (int code:{-1,2,5,16,38,1}) {
        Fight f(side);
        if (code>=0) anomaly(f,code==1?side:1-side,code);
        choose(f); before(f); effect(f,0); finish(f);
        CHECK_EQ(heals(f,side),0,"no poison on opponent: none/other anomaly/self-only poison do not heal");
    }
}
void t9062() {
    for (int side:{0,1}) {
        Fight f(side); anomaly(f,1-side,1,1);
        const int end=f.ctx().get_abnormal_status_end_round(1-side,1);
        choose(f); before(f); CHECK_EQ(end-f.ctx().roundCount,1,"last active round boundary");
        effect(f,2000); finish(f);
        CHECK_EQ(f.ctx().roundCount,end,"real round advancement reaches exact expiry");
        CHECK(!f.ctx().has_active_abnormal_status(1-side,1),"poison naturally expired");
        CHECK_EQ(f.ctx().get_abnormal_status_end_round(1-side,1),end,"real nonzero expired timestamp, not synthetic residue");
        choose(f); before(f); effect(f,0); finish(f);
        CHECK_EQ(heals(f,side),0,"expired poison cannot trigger another heal");
    }
}
void t9063() {
    for (int side:{0,1}) for (bool hide_foe:{false,true}) {
        Fight f(side); anomaly(f,1-side);
        core_api().set_anomaly_view_layers(&f.ctx(),145,hide_foe?1-side:side,1);
        CHECK(f.ctx().has_active_abnormal_status(1-side,1),"physical poison remains beneath effective view");
        choose(f); before(f); effect(f,hide_foe?0:2000); finish(f);
        core_api().set_anomaly_view_layers(&f.ctx(),145,hide_foe?1-side:side,0);
        choose(f); before(f); effect(f,2000); finish(f);
        CHECK_EQ(core_api().get_anomaly_view_layers(&f.ctx(),145,hide_foe?1-side:side),0,"formal view layer revoked");
    }
}
void t9064() {
    for (int denom:{-1,0,1,3,7}) for (int hp:{1001,kHP-1,kHP}) {
        Fight f(0,true,12666,denom); f.b->pet(0).hp()=hp; anomaly(f,1);
        choose(f); before(f);
        effect(f,denom<=0?0:std::min(kHP-hp,kHP/denom)); finish(f);
    }
}
void t9065() {
    for (int side:{0,1}) for (int mod:{-150,-100,-37,0,37}) for (bool star:{false,true}) {
        Fight f(side); anomaly(f,1-side); if (star) anomaly(f,side,38);
        f.ctx().heal_mod_pct[side]=mod;
        choose(f); before(f); effect(f,std::max(0,2000*(100+mod+(star?30:0))/100)); finish(f);
    }
}
void t9066() {
    for (int side:{0,1}) for (int mode=0;mode<3;++mode) {
        Fight f(side); anomaly(f,1-side); choose(f); before(f);
        auto coverage=coverage_all();
        if (mode==1) coverage=state_coverage_bit(State::BATTLE_ROUND_END);
        const int target=mode==2?1-side:side;
        const int h=f.ctx().grant_immunity(target,ImmunityType::HEAL_BLOCK,coverage,0,8,0,false,EffectScope::ON_STAGE,0,145);
        CHECK(h>0,"formal heal-block ticket installed");
        bool visible=false; const auto full=Json::parse(f.b->dump());
        for (const auto& t:full.at("ruleTickets")) if (t.at("grantId")==h && t.at("target")==target) visible=true;
        CHECK(visible,"fullstate exposes real blocker");
        effect(f,mode==0?0:2000); if (mode==0) CHECK_EQ(f.ctx().ws.last_heal_amount[side],0,"blocked formal heal clears ledger");
        finish(f); f.ctx().revoke_immunity(target,h);
        choose(f); before(f); effect(f,2000); finish(f);
    }
}
void t9067() {
    for (int side:{0,1}) for (bool first:{false,true}) {
        Fight f(side,first); anomaly(f,1-side);
        f.b->pet(1-side).shield_bank_.add(0,20000,145,0);
        choose(f); before(f);
        const int hp=f.b->pet(1-side).hp(),shield=f.b->pet(1-side).shield_bank_.total();
        effect(f,2000);
        reach(f,f.ctx().is_second_mover(side)?State::BATTLE_SECOND_AFTER_ACTION:State::BATTLE_FIRST_AFTER_ACTION);
        CHECK(f.ctx().ws.raw_attack_damage[side]>0,"real red damage formula executed");
        CHECK_EQ(f.b->pet(1-side).hp(),hp,"shield fully absorbs actual red damage");
        CHECK(f.b->pet(1-side).shield_bank_.total()<shield,"real shield consumed, not damage bypass fixture");
        CHECK_EQ(heal_total(f,side),2000,"shield all-block is not an extra positive-red-damage gate");
        finish(f);
    }
}
void t9068() {
    for (int side:{0,1}) for (bool first:{false,true}) for (int move:{12666,15086}) for (int mode=0;mode<7;++mode) {
        Fight f(side,first,move); anomaly(f,1-side);
        if (mode==1) { f.b->pet(side).skills[0].must_hit=false; f.b->pet(side).skills[0].accuracy=0; }
        if (mode==2) REQUIRE(seal_skill(&f.ctx(),1-side,side,695,true,true,1)>0);
        if (mode==3 || mode==4) hit_effect_invalid(&f.ctx(),1-side,mode==3?HitInvalidMode::kEffectsOnly:HitInvalidMode::kFullNull,1,false,695);
        if (mode==5) anomaly(f,side,6,4);
        const int seq=f.ctx().skill_use_seq[side]; choose(f,mode==6?1:0); finish(f);
        CHECK_EQ(heals(f,side),mode==0?1:0,"normal positive control vs miss/seal/effect-invalid/full-null/control/not-selected");
        if (mode==0) CHECK_EQ(heal_total(f,side),2000,"normal full-round positive control");
        if (mode==5) CHECK_EQ(f.ctx().skill_use_seq[side],seq,"real control prevents use");
        no_resident(f);
    }
}
void t9069() {
    for (int side:{0,1}) {
        Fight f(side); anomaly(f,1-side); choose(f); before(f); effect(f,2000); finish(f);
        choose(f,1); finish(f); CHECK_EQ(heals(f,side),0,"plain next attack has no leftover145 callback"); no_resident(f);
        choose(f,-1); finish(f); CHECK_EQ(heals(f,side),0,"idle next round has no leftover145 callback");
        choose(f); before(f); effect(f,2000); finish(f);
        const int poison=1; CHECK_EQ(cure_anomalies(&f.ctx(),1-side,&poison,1),1,"formal cure removes live poison");
        choose(f); before(f); effect(f,0); finish(f); CHECK_EQ(heals(f,side),0,"fresh use rechecks current target status");
    }
    for (bool first:{false,true}) {
        Fight f(0,first,12666,-999,true); anomaly(f,0); anomaly(f,1);
        choose(f,0,0); finish(f);
        CHECK_EQ(heals(f,0),1,"mirrored owner0 gets one heal"); CHECK_EQ(heal_total(f,0),2000,"owner0 own maxHP/3");
        CHECK_EQ(heals(f,1),1,"mirrored owner1 gets one heal"); CHECK_EQ(heal_total(f,1),3000,"owner1 own distinct maxHP/3"); no_resident(f);
    }
}
} // namespace
int main(int argc,char** argv) {
    REQUIRE(PetFactory::initialize_runtime_data()); sbs_srand(517);
    const std::array<std::pair<int,void(*)()>,10> cases{{
        {9060,&t9060},{9061,&t9061},{9062,&t9062},{9063,&t9063},{9064,&t9064},
        {9065,&t9065},{9066,&t9066},{9067,&t9067},{9068,&t9068},{9069,&t9069}}};
    const int selected=argc==2?std::atoi(argv[1]):0;
    CHECK(selected==0 || (selected>=9060 && selected<=9069),"valid isolated MUT subcase");
    for (const auto& [id,run]:cases) if (selected==0 || selected==id) {
        std::cout<<"[T"<<id<<"] BEGIN"<<std::endl; run(); std::cout<<"[T"<<id<<"] PASS"<<std::endl;
    }
    std::cout<<"scenario_9060_k517_poison_heal PASS"<<std::endl;
}
