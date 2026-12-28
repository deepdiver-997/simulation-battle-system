// K515 · T9040–T9049：1321，仅新插件，真实 BattleFsm 与三条完整官方载体链。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets 。双表2参、三条链见T9040。
// 清弱/消强两次正式调用分别受下降锁/护强保护，返回任一>0才一次现代概率申报。
// 〔源: src/primitives/battle_primitives.cpp:1579-1605〕
// 〔源: src/primitives/battle_primitives.cpp:1638-1659〕
// 0/37/100仅经正式 EffectParamOverride 构造纯链技能，不写库、不直接调用被测函数；
// 在真实 SKILL_EFFECT 前播种，断言MINSTD精确状态及LOW_CHANCE事件锁一次申报。
// 〔源: include/primitives/battle_primitives.h:81-95〕
// 〔源: src/primitives/battle_primitives.cpp:231-264〕
// 当前时长沿默认2；先后手/失效沿普通HIT路由。免疫、反弹、抗性、转化为内核契约回归，
// 不声称新增官方实测裁决；boss标记列表和PVE差异不在本单范围。
// 〔源: src/entities/skills.cpp:193-195〕
// 〔源: src/entities/skills.cpp:1093-1105〕
// 38258先1321烧伤再1048采样，31757后1242保持本次倍率及随机序列；不隔离成假单链。
// 〔源: resources/moves_lib/effect_batch8.cpp:863-881〕
// 〔源: resources/moves_lib/j_prob_mult_ramp.cpp:43-78〕

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <entities/pet_factory.h>
#include <nlohmann/json.hpp>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
using Json = nlohmann::json;
using Levels = std::array<int, 6>;
constexpr int kPure = 36940;
constexpr Levels kZero{0,0,0,0,0,0};
constexpr Levels kSelf{-2,3,-1,2,-2,6};
constexpr Levels kFoe{2,-3,1,-2,2,-6};
constexpr Levels kSelfAfter{0,3,0,2,0,6};
constexpr Levels kFoeAfter{0,-3,0,-2,0,-6};
std::uint64_t next(std::uint64_t x) { return (x * 16807u) % 2147483647u; }

ElfPet pet(int move, int speed, int pct = -1) {
    auto p = make_pet(1,"K515",{move,10004,10630,20004,kPure},speed,80,20000);
    if (pct >= 0) {
        CHECK_EQ(move,kPure,"probability fixture uses only real pure carrier");
        const auto m = official_data::OfficialDataStore::instance().repository().load_monster(4572);
        REQUIRE(m.has_value());
        p.skills[0] = Skills(move,*m,std::vector<EffectParamOverride>{{move,1321,0,pct}});
    }
    for (auto& s:p.skills) { s.must_hit=true; s.accuracy=100; s.critical_strike_rate=0; s.pp=100; }
    return p;
}
struct Fight {
    int owner;
    int move;
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    Fight(int side=0,bool first=true,int carrier=kPure,int pct=-1,bool mirror=false)
        :owner(side),move(carrier) {
        auto p=pet(carrier,first?10000:10,pct);
        auto q=pet(mirror?kPure:10004,first?10:10000);
        b=std::make_unique<ScenarioBattle>(make_party(side==0?p:q),make_party(side==0?q:p));
        b->start(); ctx().event_center_.set_delivery_sink(&events);
    }
    BattleContext& ctx() { return b->ctx(); }
};
void reach(Fight& f,State target) {
    for (int i=0;i<100 && f.b->state()!=target && f.b->state()!=State::FINISHED;++i) f.b->step();
    CHECK(f.b->state()==target,"bounded real FSM reaches required state");
}
void choose(Fight& f,int slot=0,int other=-2) {
    if (other==-2) other=f.move==31757?2:1;
    f.events.clear(); f.ctx().debug_step_mode=true;
    const std::array<int,2> slots=f.owner==0?std::array<int,2>{slot,other}:std::array<int,2>{other,slot};
    for (int side:{0,1}) f.b->submit_operation(side,slots[side]<0?Action::NONE:Action::SELECT_SKILL,
                                              std::max(0,slots[side]));
    f.ctx().debug_step_mode=false;
}
State own_state(Fight& f) {
    return f.ctx().is_second_mover(f.owner)?State::BATTLE_SECOND_SKILL_EFFECT:State::BATTLE_FIRST_SKILL_EFFECT;
}
void before_effect(Fight& f) {
    reach(f,State::BATTLE_FIRST_MOVE_RIGHT); f.b->step(); reach(f,own_state(f)); f.events.clear();
}
void resolve(Fight& f) { before_effect(f); f.b->step(); }
void finish(Fight& f) {
    const int round=f.ctx().roundCount; f.b->drive();
    CHECK_EQ(f.ctx().roundCount,round+1,"bounded one real round finishes");
}
void set_levels(Fight& f,int side,const Levels& values) {
    for (int i=0;i<6;++i) {
        const int delta=values[i]-f.ctx().ability_levels[side][i];
        if (delta) REQUIRE(stat_change(&f.ctx(),side,i,delta)==StatChangeResult::SUCCESS);
    }
}
void levels(Fight& f,int side,const Levels& expected) {
    for (int i=0;i<6;++i) {
        CHECK_EQ(f.ctx().ability_levels[side][i],expected[i],"exact body level and sign");
        CHECK_EQ(f.ctx().ws.view_levels[side][i],expected[i],"formal primitive synchronizes view");
    }
}
bool active(Fight& f,int side,int code=6) { return f.ctx().has_active_abnormal_status(side,code); }
int count(Fight& f,EventType type,int actor=-2,int target=-2,int amount=-1) {
    int n=0;
    for (const auto& e:f.events) if (e.type==type && (actor==-2 || e.actor==actor)
        && (target==-2 || e.target==target) && (amount<0 || e.amount==amount)) ++n;
    return n;
}
void attempt(Fight& f,int expected,int pct) {
    CHECK_EQ(count(f,EventType::EVENT_ANOMALY_ATTACH_LOW_CHANCE,f.owner,1-f.owner,pct),expected,
             "one official chance declaration, none on failed clear");
    for (const auto& e:f.events) if (e.type==EventType::EVENT_ANOMALY_ATTACH_LOW_CHANCE) {
        CHECK_EQ(e.chance_source,static_cast<int>(ChanceSource::Skill),"formal Skill source");
        CHECK(e.state==static_cast<int>(own_state(f)),"declaration at own SKILL_EFFECT only");
    }
}
int protect(Fight& f,int side,ImmunityType type,int counts=0,std::uint64_t mask=0) {
    const int h=f.ctx().grant_immunity(side,type,coverage_all(),mask,8,0,false,
                                     EffectScope::ON_STAGE,counts,1684);
    CHECK(h>0,"formal protection handle installed"); return h;
}
void gate(Fight& f,int side,int result,ChanceSource source=ChanceSource::Skill) {
    REQUIRE(f.ctx().grant_chance_gate(side,1321,ChanceTag::AnomalyAttach,100,result,result,
                                    chance_source_bit(source),0)>0);
}
void dual(Fight& f) { set_levels(f,f.owner,kSelf); set_levels(f,1-f.owner,kFoe); }
void cleared(Fight& f) { levels(f,f.owner,kSelfAfter); levels(f,1-f.owner,kFoeAfter); }
void no_resident(Fight& f) {
    const auto full=Json::parse(f.b->dump());
    for (const auto& bucket:full.at("skillEffects")) for (const auto& e:bucket.at("effects"))
        CHECK(e.at("effectId")!=1321 || e.at("actionOneShot")==true || e.at("isExpired")==true,
              "1321 creates no resident window");
    for (const auto& t:full.at("ruleTickets")) CHECK(t.at("sourceEffectId")!=1321 ||
        t.at("category")==static_cast<int>(RuleCategory::CHANCE_GATE),"1321 adds no private rule ticket");
    // Pure carrier and plain opponent have no unrelated plugin storage.
    if (f.move==kPure) CHECK(f.ctx().plugin_storage.empty(),"1321 adds no private plugin storage");
}
void positive(int side) {
    Fight f(side); dual(f); choose(f); resolve(f); cleared(f);
    CHECK(active(f,1-side),"positive real carrier fear lands on opponent"); finish(f);
}
int red(Fight& f) {
    int total=0;
    for (const auto& e:f.events) if (e.type==EventType::EVENT_TAKE_DAMAGE && e.actor==f.owner
        && e.target==1-f.owner && e.damage_kind==static_cast<int>(DamageKind::NORMAL)) total+=e.amount;
    return total;
}

void t9040() {
    using Chain=std::vector<std::pair<int,std::vector<int>>>;
    const std::vector<std::pair<int,Chain>> chains{
        {31757,{{1321,{100,6}},{1242,{20,2,10,3}}}},
        {36940,{{1321,{100,6}}}},
        {38258,{{1321,{100,2}},{1048,{50}},{698,{100,2}}}}
    };
    auto& repo=official_data::OfficialDataStore::instance().repository();
    for (const auto& [move,expected]:chains) {
        const auto actual=repo.load_skill_effects(move);
        CHECK_EQ(actual.size(),expected.size(),"complete real chain length, not isolated effect");
        for (std::size_t i=0;i<expected.size();++i) {
            CHECK_EQ(actual[i].effect_id,expected[i].first,"full official effect order");
            CHECK(actual[i].args==expected[i].second,"both metadata counts consumed with zero residual");
        }
        for (int side:{0,1}) for (bool first:{false,true}) {
            Fight f(side,first,move); dual(f); choose(f); before_effect(f);
            CHECK_EQ(f.ctx().is_second_mover(side),!first,"real equal-priority speed determines first/second");
            levels(f,side,kSelf); levels(f,1-side,kFoe);
            CHECK(!active(f,1-side,move==38258?2:6),"selection and execution do not pre-apply 1321");
            f.b->step(); cleared(f);
            CHECK(active(f,1-side,move==38258?2:6),"official anomaly argument, target opponent");
            CHECK(!active(f,side,move==38258?2:6),"no accidental self anomaly");
            CHECK_EQ(count(f,EventType::EVENT_STAT_CHANGED,-1,side),3,"clear exactly three negative slots");
            CHECK_EQ(count(f,EventType::EVENT_STAT_CHANGED,-1,1-side),3,"clear exactly three positive slots");
            CHECK_EQ(count(f,EventType::EVENT_STAT_BOOSTS_LOST,-1,1-side,3),1,"formal boost-lost response once");
            CHECK_EQ(count(f,EventType::EVENT_ANOMALY_APPLIED,side,1-side,move==38258?2:6),1,"dual clear emits one applied");
            if (move==38258) CHECK_EQ(f.ctx().ws.damage_add_extra_mul[side][0],50,"following 1048 reads new burn this attack");
            no_resident(f); finish(f);
        }
    }
}
void t9041() {
    for (int side:{0,1}) for (int slot=0;slot<6;++slot) for (bool self_clear:{false,true}) {
        Fight f(side);
        Levels self{1,2,3,4,5,6},foe{-1,-2,-3,-4,-5,-6};
        if (self_clear) self[slot]=-6; else foe[slot]=6;
        set_levels(f,side,self); set_levels(f,1-side,foe); choose(f); resolve(f);
        if (self_clear) self[slot]=0; else foe[slot]=0;
        levels(f,side,self); levels(f,1-side,foe);
        CHECK(active(f,1-side),"either one real cleared slot is sufficient");
        CHECK_EQ(count(f,EventType::EVENT_STAT_CHANGED),1,"no clearing opposite signs or sides");
        finish(f);
    }
}
void t9042() {
    for (int side:{0,1}) for (bool mixed:{false,true}) {
        Fight f(side);
        const Levels self=mixed?Levels{1,2,3,4,5,6}:kZero;
        const Levels foe=mixed?Levels{-1,-2,-3,-4,-5,-6}:kZero;
        set_levels(f,side,self); set_levels(f,1-side,foe); gate(f,1-side,100);
        choose(f); resolve(f); levels(f,side,self); levels(f,1-side,foe);
        CHECK(!active(f,1-side),"no eligible clear means no anomaly even when gate forces100");
        CHECK(!f.ctx().ws.anomaly_applied_by_opponent[1-side],"failed clear never enters formal anomaly action");
        CHECK_EQ(count(f,EventType::EVENT_STAT_CHANGED),0,"no clear events for wrong-sign-only levels");
        finish(f); no_resident(f); positive(side);
    }
}
void t9043() {
    for (int side:{0,1}) for (int mask=0;mask<4;++mask) {
        Fight f(side); dual(f);
        int drop=0,boost=0;
        if (mask&1) drop=protect(f,side,ImmunityType::STAT_DROP_LOCK);
        if (mask&2) boost=protect(f,1-side,ImmunityType::STAT_CLEAR);
        const auto full=Json::parse(f.b->dump());
        for (int h:{drop,boost}) if (h>0) {
            bool found=false;
            for (const auto& t:full.at("ruleTickets")) if (t.at("grantId")==h) found=true;
            CHECK(found,"fullstate exposes actual lock ticket");
        }
        gate(f,1-side,0); choose(f); resolve(f);
        levels(f,side,(mask&1)?kSelf:kSelfAfter); levels(f,1-side,(mask&2)?kFoe:kFoeAfter);
        attempt(f,mask==3?0:1,0);
        CHECK(!active(f,1-side),"chance gate blocks anomaly but never undoes successful clear");
        CHECK_EQ(count(f,EventType::EVENT_STAT_CHANGED),3*((mask&1?0:1)+(mask&2?0:1)),"protected clearing returns0, no raw writes");
        finish(f);
        if (drop) f.ctx().revoke_immunity(side,drop);
        if (boost) f.ctx().revoke_immunity(1-side,boost);
        positive(side);
    }
    for (int side:{0,1}) {
        Fight f(side); dual(f);
        protect(f,side,ImmunityType::STAT_DROP); protect(f,side,ImmunityType::STAT_CLEAR);
        protect(f,1-side,ImmunityType::STAT_DROP_LOCK);
        choose(f); resolve(f); cleared(f);
        CHECK(active(f,1-side),"ordinary stat immunity and opposite-side locks do not stop intended clears"); finish(f);
    }
}
void t9044() {
    for (int side:{0,1}) for (int pct:{0,37,100}) for (unsigned seed:{1u,10u}) {
        Fight f(side,true,kPure,pct); dual(f); choose(f); before_effect(f);
        f.ctx().seed_rng(seed); f.b->step(); cleared(f);
        const bool lands=pct==100 || (pct>0 && next(seed)%100<static_cast<unsigned>(pct));
        CHECK_EQ(active(f,1-side),lands,"0/37/100 exact real declared probability result");
        CHECK_EQ(f.ctx().rng().state(),pct>0 && pct<100?next(seed):seed,"exactly one formal roll, endpoints none");
        attempt(f,pct<=50?1:0,pct); finish(f); no_resident(f);
    }
    for (int side:{0,1}) {
        Fight f(side,true,kPure,37); choose(f); before_effect(f); f.ctx().seed_rng(10); f.b->step();
        CHECK_EQ(f.ctx().rng().state(),10,"no eligible clear consumes no RNG"); attempt(f,0,37); finish(f); positive(side);
    }
}
void t9045() {
    for (int side:{0,1}) for (int pct:{0,37,100}) for (int result:{0,100}) {
        Fight f(side,true,kPure,pct); dual(f); gate(f,1-side,result); choose(f); before_effect(f);
        f.ctx().seed_rng(10); f.b->step(); cleared(f);
        CHECK_EQ(active(f,1-side),result==100,"gate rewrites before any roll including explicit zero");
        CHECK_EQ(f.ctx().rng().state(),10,"gate endpoint needs no RNG and no pre-roll");
        attempt(f,result==0?1:0,result); finish(f);
    }
    for (int side:{0,1}) for (bool wrong_side:{false,true}) {
        Fight f(side); dual(f);
        gate(f,wrong_side?side:1-side,0,wrong_side?ChanceSource::Skill:ChanceSource::SoulMark);
        choose(f); resolve(f); cleared(f);
        CHECK(active(f,1-side),"unrelated side/source chance ticket does not govern Skill declaration"); finish(f);
    }
}
void t9046() {
    for (int side:{0,1}) for (int mode=0;mode<5;++mode) {
        Fight f(side); dual(f); int h=0;
        if (mode==0 || mode==2) h=protect(f,1-side,ImmunityType::ANOMALY,2,std::uint64_t{1}<<6);
        if (mode==1) REQUIRE(f.b->pet(1-side).resistance.setControlSlot(0,6,100));
        if (mode==2) f.ctx().rule_center_.grant_reflect(1-side,-1,1321,1-side,1);
        if (mode==3) f.ctx().rule_center_.grant_attach_ban(1-side,1321,side,
            RuleCenter::kAttachBanAnomaly,coverage_all(),8,0);
        if (mode==4) f.ctx().anomaly_conversion[1-side][6]=2;
        choose(f); resolve(f); cleared(f);
        CHECK(!active(f,1-side),"modern immunity/resistance/reflect/ban/conversion no original fear");
        if (mode==0 || mode==2) {
            CHECK_EQ(count(f,EventType::EVENT_ANOMALY_IMMUNED,side,1-side,6),1,"one immunity response, not per cleared side/slot");
            bool found=false;
            const auto full=Json::parse(f.b->dump());
            for (const auto& t:full.at("ruleTickets")) if (t.at("grantId")==h && t.at("target")==1-side) {
                CHECK(t.at("counts")==1,"one of two counted immunities consumed"); found=true;
            }
            CHECK(found,"remaining counted immunity visible in fullstate");
        }
        if (mode==1) CHECK_EQ(count(f,EventType::EVENT_ANOMALY_RESISTED,side,1-side,6),1,"formal resistance once");
        if (mode==2) CHECK(active(f,side),"formal reflection returns to actor once");
        if (mode==3) CHECK(!f.ctx().ws.anomaly_applied_by_opponent[1-side],"attach ban stops before declaration action");
        if (mode==4) CHECK(active(f,1-side,2),"formal conversion applies burn instead");
        finish(f); positive(side);
    }
}
void t9047() {
    for (int side:{0,1}) for (int move:{31757,38258}) {
        int damage[2]{0,0}; std::uint64_t rng[2]{0,0};
        for (int clear=0;clear<2;++clear) {
            Fight f(side,true,move);
            if (clear) set_levels(f,side,Levels{0,0,0,0,0,-1}); // accuracy slot; must-hit carrier control unchanged
            choose(f); before_effect(f); f.ctx().seed_rng(1); f.b->step();
            CHECK_EQ(active(f,1-side,move==38258?2:6),clear==1,"real full-chain clear/no-clear state differential");
            if (move==38258) CHECK_EQ(f.ctx().ws.damage_add_extra_mul[side][0],clear?50:0,"1321 precedes following1048 sample");
            else CHECK_EQ(f.ctx().ws.damage_add_pct[side],100,"following1242 still rolls once and doubles this hit");
            rng[clear]=f.ctx().rng().state(); finish(f); damage[clear]=red(f);
            CHECK(damage[clear]>0,"real attack damage path reached");
        }
        CHECK_EQ(rng[0],rng[1],"100%1321 does not steal random draw from adjacent full-chain effect");
        if (move==38258) CHECK(damage[1]>damage[0]*14/10 && damage[1]<damage[0]*16/10,
                              "new burn causes following1048 real approximately1.5x damage");
        else CHECK_EQ(damage[0],damage[1],"1242 same seeded result with/without successful clear");
    }
}
void t9048() {
    for (int side:{0,1}) for (int move:{31757,kPure,38258}) for (bool first:{false,true}) for (int mode=0;mode<6;++mode) {
        Fight f(side,first,move); dual(f);
        if (mode==0) { f.b->pet(side).skills[0].must_hit=false; f.b->pet(side).skills[0].accuracy=0; }
        if (mode==1) REQUIRE(seal_skill(&f.ctx(),1-side,side,695,true,true,1)>0);
        if (mode==2 || mode==3) hit_effect_invalid(&f.ctx(),1-side,
            mode==2?HitInvalidMode::kEffectsOnly:HitInvalidMode::kFullNull,1,false,695);
        if (mode==4) REQUIRE(apply_anomaly_raw(&f.ctx(),side,6,4,side)==ApplyAnomalyResult::SUCCESS);
        const int seq=f.ctx().skill_use_seq[side];
        choose(f,mode==5?1:0); finish(f);
        levels(f,side,kSelf); levels(f,1-side,kFoe);
        CHECK(!active(f,1-side,move==38258?2:6),"miss/seal/effects-only/full-null/control/not-selected never execute1321");
        CHECK_EQ(count(f,EventType::EVENT_ANOMALY_APPLIED,side,1-side),0,"failure branch has no anomaly fallback");
        if (mode==4) CHECK_EQ(f.ctx().skill_use_seq[side],seq,"control prevents real skill execution");
        if (mode==2) CHECK(red(f)>0,"effects-only keeps real red damage while clearing suppressed");
        if (mode==0 || mode==1 || mode==3 || mode==4) CHECK_EQ(red(f),0,"null execution has no red damage");
        no_resident(f);
    }
    positive(0); positive(1);
}
void t9049() {
    for (int side:{0,1}) {
        Fight f(side); dual(f); gate(f,1-side,0); choose(f); resolve(f); cleared(f); attempt(f,1,0); finish(f);
        dual(f); choose(f,1); finish(f); levels(f,side,kSelf); levels(f,1-side,kFoe);
        CHECK_EQ(count(f,EventType::EVENT_ANOMALY_ATTACH_LOW_CHANCE),0,"not-selected attack does not retain1321 callback");
        choose(f,-1); finish(f); levels(f,side,kSelf); levels(f,1-side,kFoe);
        choose(f); resolve(f); cleared(f); attempt(f,1,0); finish(f); no_resident(f);
        choose(f); resolve(f); attempt(f,0,0); finish(f);
    }
    for (bool first:{false,true}) {
        Fight f(0,first,kPure,-1,true); dual(f);
        protect(f,0,ImmunityType::ANOMALY,2); protect(f,1,ImmunityType::ANOMALY,2);
        choose(f,0,0); finish(f); levels(f,0,kZero); levels(f,1,kZero);
        CHECK_EQ(count(f,EventType::EVENT_ANOMALY_IMMUNED,0,1,6),1,"first or second player has one response");
        CHECK_EQ(count(f,EventType::EVENT_ANOMALY_IMMUNED,1,0,6),1,"mirror side independently has one response");
        no_resident(f);
    }
}
} // namespace
int main(int argc,char** argv) {
    REQUIRE(PetFactory::initialize_runtime_data()); sbs_srand(515);
    const std::array<std::pair<int,void(*)()>,10> cases{{
        {9040,&t9040},{9041,&t9041},{9042,&t9042},{9043,&t9043},{9044,&t9044},
        {9045,&t9045},{9046,&t9046},{9047,&t9047},{9048,&t9048},{9049,&t9049}}};
    const int selected=argc==2?std::atoi(argv[1]):0;
    CHECK(selected==0 || (selected>=9040 && selected<=9049),"valid isolated MUT case number");
    for (const auto& [id,run]:cases) if (selected==0 || selected==id) {
        std::cout<<"[T"<<id<<"] BEGIN"<<std::endl; run(); std::cout<<"[T"<<id<<"] PASS"<<std::endl;
    }
    std::cout<<"scenario_9040_k515_dual_clear_anomaly PASS"<<std::endl;
}
