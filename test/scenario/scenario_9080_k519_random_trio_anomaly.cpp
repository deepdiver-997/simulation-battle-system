// K519 · T9080–T9086（9087–9089保留未用）：596，独立真实BattleFsm，不直调被测体。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets ，两实载完整链16168/37228。
// 16168原始四尾参是历史异例，loader只切概率100；37228零参兄弟784保持在链上。
// 〔源: docs_local/docs/05-任务清单/已收官/R组修复工单.md:28〕
// 〔源: src/db/official_data_repository.cpp:170-180〕
// 普通HIT、镜像SKILL_EFFECT；非官局实测，Modern/等槽小池沿74与正式随机原语。
// 〔源: src/entities/skills.cpp:193-195〕 〔源: src/entities/skills.cpp:290-292〕
// 〔源: resources/moves_lib/j_random_trio_anomaly.cpp:38-49〕
// 精确种子仅锁现有原语契约，不声称官方RNG/列表顺序；一次子句门+一次抽取，不补抽。
// 〔源: src/primitives/battle_primitives.cpp:507-539〕
// 显式0在闸门前早退是既有缺口，0→100仍0并无低概率事件，不用插件补骰掩盖。
// 〔源: src/primitives/battle_primitives.cpp:498-500〕
// 未确认596独有时长，沿公共默认2；同种不缩短。无新storage/票/驻留窗，检查fullstate。
// 〔源: include/primitives/battle_primitives.h:67-69〕
// 〔源: src/primitives/battle_primitives.cpp:389-404〕

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>
#include <entities/pet_factory.h>
#include <nlohmann/json.hpp>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Action=BattleFsm::ActionType;
using Json=nlohmann::json;
constexpr std::array<int,3> kPool{5,1,2};
std::uint64_t next(std::uint64_t s) { return s*16807u%2147483647u; }
int picked(std::uint64_t s) { return kPool[next(s)%3]; }
ElfPet pet(int move,int speed,int pct=-1) {
    auto p=make_pet(1,"K519",{move,10004,10630,10004,10004},speed,80,20000);
    if (move==16168 || move==37228) {
        const auto m=official_data::OfficialDataStore::instance().repository().load_monster(move==16168?2476:4624);
        REQUIRE(m.has_value());
        p.skills[0]=Skills(move,*m,pct<0?std::vector<EffectParamOverride>{}:
                           std::vector<EffectParamOverride>{{move,596,0,pct}});
    }
    for (auto& s:p.skills) { s.must_hit=true; s.accuracy=100; s.critical_strike_rate=0; s.pp=100; }
    return p;
}
struct Fight {
    int owner,move;
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    Fight(int side=0,bool first=true,int carrier=16168,int pct=-1):owner(side),move(carrier) {
        auto p=pet(carrier,first?10000:10,pct),q=pet(10004,first?10:10000);
        b=std::make_unique<ScenarioBattle>(make_party(side==0?p:q),make_party(side==0?q:p));
        b->start(); ctx().event_center_.set_delivery_sink(&events);
    }
    BattleContext& ctx() { return b->ctx(); }
};
void reach(Fight& f,State s) {
    for (int i=0;i<100 && f.b->state()!=s && f.b->state()!=State::FINISHED;++i) f.b->step();
    CHECK(f.b->state()==s,"bounded real FSM reaches requested state");
}
void choose(Fight& f,int slot=0) {
    f.events.clear(); f.ctx().debug_step_mode=true;
    const int other=f.move==37228?2:1; // real clean priority3 attack matches37228; speed breaks tie
    for (int side:{0,1}) {
        const int s=side==f.owner?slot:other;
        f.b->submit_operation(side,s<0?Action::NONE:Action::SELECT_SKILL,std::max(0,s));
    }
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
    CHECK_EQ(f.ctx().roundCount,round+1,"one bounded real round completes");
}
int events(Fight& f,EventType type,int code=-1,int target=-1) {
    int n=0; for (const auto& e:f.events) if (e.type==type && (code<0 || e.amount==code)
        && (target<0 || e.target==target)) ++n;
    return n;
}
int trio(Fight& f,int side) {
    int n=0; for (int code:kPool) n+=f.ctx().has_active_abnormal_status(side,code); return n;
}
void exact(Fight& f,int code,int target=-1) {
    if (target<0) target=1-f.owner;
    for (int id:kPool) CHECK_EQ(f.ctx().has_active_abnormal_status(target,id),id==code,"exact selected small-pool anomaly");
    if (code>=0) CHECK_EQ(f.ctx().get_abnormal_status_end_round(target,code)-f.ctx().roundCount,2,"unchanged default duration2");
}
void declaration(Fight& f,int pct,int n) {
    CHECK_EQ(events(f,EventType::EVENT_ANOMALY_ATTACH_LOW_CHANCE),n,"one formal clause declaration iff existing primitive emits it");
    for (const auto& e:f.events) if (e.type==EventType::EVENT_ANOMALY_ATTACH_LOW_CHANCE) {
        CHECK_EQ(e.actor,f.owner,"probability actor is owner"); CHECK_EQ(e.target,1-f.owner,"probability target is opponent");
        CHECK_EQ(e.amount,pct,"declared actual gate-rewritten probability");
        CHECK_EQ(e.chance_source,static_cast<int>(ChanceSource::Skill),"formal Skill source");
        CHECK_EQ(e.state,static_cast<int>(own_state(f)),"declaration at own SKILL_EFFECT");
    }
}
void gate(Fight& f,int side,int result,ChanceSource source=ChanceSource::Skill) {
    REQUIRE(f.ctx().grant_chance_gate(side,9088,ChanceTag::AnomalyAttach,100,result,result,chance_source_bit(source),0)>0);
}
void no_resident(Fight& f) {
    const auto full=Json::parse(f.b->dump());
    for (const auto& bucket:full.at("skillEffects")) for (const auto& e:bucket.at("effects"))
        CHECK(e.at("effectId")!=596 || e.at("actionOneShot")==true || e.at("isExpired")==true,"596 creates no resident window");
    for (const auto& t:full.at("ruleTickets")) CHECK(t.at("sourceEffectId")!=596,"596 grants no rule ticket");
    if (f.move==16168) CHECK(f.ctx().plugin_storage.empty(),"596 creates no private storage");
}
void t9080() {
    auto& repo=official_data::OfficialDataStore::instance().repository();
    for (int move:{16168,37228}) {
        const auto chain=repo.load_skill_effects(move);
        CHECK_EQ(chain.size(),move==16168?1u:2u,"complete actual carrier chain length");
        CHECK_EQ(chain[0].effect_id,596,"596 remains first in actual chain");
        CHECK_EQ(chain[0].arg_count,1,"actual loader uses one probability parameter");
        CHECK(chain[0].args==std::vector<int>{100},"four legacy tail values never become pool/weights/time");
        if (move==37228) { CHECK_EQ(chain[1].effect_id,784,"zero-arg sibling remains in full chain"); CHECK(chain[1].args.empty(),"784 consumes zero args"); }
        for (int side:{0,1}) for (bool first:{false,true}) for (unsigned seed:{1u,2u,3u}) {
            Fight f(side,first,move); choose(f); before(f);
            CHECK_EQ(f.ctx().is_second_mover(side),!first,"real clean equal-priority speed tests both move orders");
            CHECK_EQ(trio(f,1-side),0,"no selection/usage-time preapplication");
            CHECK(f.b->state()==own_state(f),"about to execute own SKILL_EFFECT");
            f.ctx().seed_rng(seed); f.b->step(); exact(f,picked(seed));
            CHECK_EQ(trio(f,side),0,"no accidental self anomaly");
            CHECK_EQ(events(f,EventType::EVENT_ANOMALY_APPLIED),1,"one anomaly per real successful use");
            CHECK_EQ(f.ctx().rng().state(),next(seed),"100 percent: one pool draw, no chance draw");
            for (const auto& e:f.events) if (e.type==EventType::EVENT_ANOMALY_APPLIED) {
                CHECK_EQ(e.actor,side,"correct mirrored anomaly actor"); CHECK_EQ(e.target,1-side,"correct mirrored anomaly target");
                // APPLIED has no state payload on this kernel; bounded before/step/after proves timing.
            }
            finish(f); no_resident(f);
        }
    }
    Fight f; f.b->pet(1).shield_bank_.add(0,20000,9088,0); choose(f); before(f);
    f.ctx().seed_rng(1); f.b->step(); exact(f,picked(1));
    const int hp=f.b->pet(1).hp(); reach(f,State::BATTLE_FIRST_AFTER_ACTION);
    CHECK_EQ(f.b->pet(1).hp(),hp,"shield absorbs all red damage");
    CHECK(f.b->pet(1).shield_bank_.total()<20000,"real damage consumes shield");
    CHECK_EQ(events(f,EventType::EVENT_ANOMALY_APPLIED),1,"zero actual red damage does not erase successful effect"); finish(f);
}
void t9081() {
    for (int pct:{0,37,100}) for (unsigned seed:{1u,10u}) {
        Fight f(0,true,16168,pct); choose(f); before(f); f.ctx().seed_rng(seed); f.b->step();
        const bool lands=pct==100 || (pct>0 && next(seed)%100<static_cast<unsigned>(pct));
        exact(f,lands?picked(pct==100?seed:next(seed)):-1);
        const auto expected=pct==0?seed:(pct==100 || !lands?next(seed):next(next(seed)));
        CHECK_EQ(f.ctx().rng().state(),expected,"0/mid/100 exact single clause probability then one pool draw, no redraw");
        CHECK_EQ(events(f,EventType::EVENT_ANOMALY_APPLIED),lands?1:0,"single formal anomaly application");
        declaration(f,pct,pct>0 && pct<=50?1:0); finish(f); no_resident(f);
    }
}
void t9082() {
    for (int pct:{37,100}) for (int result:{0,100}) {
        Fight f(1,true,16168,pct); gate(f,0,result); choose(f); before(f); f.ctx().seed_rng(10); f.b->step();
        exact(f,result==100?picked(10):-1); declaration(f,result,result==0?1:0);
        CHECK_EQ(f.ctx().rng().state(),result==100?next(10):10u,"gate before any local roll; rewritten endpoint no chance draw"); finish(f);
    }
    for (bool wrong_side:{false,true}) {
        Fight f; gate(f,wrong_side?0:1,0,wrong_side?ChanceSource::Skill:ChanceSource::SoulMark);
        choose(f); before(f); f.ctx().seed_rng(1); f.b->step(); exact(f,picked(1)); finish(f);
    }
    Fight zero(0,true,16168,0); gate(zero,1,100); choose(zero); before(zero); zero.ctx().seed_rng(1); zero.b->step();
    exact(zero,-1); declaration(zero,0,0); CHECK_EQ(zero.ctx().rng().state(),1u,"known primitive zero early-return: no chance/pool RNG even under force100"); finish(zero);
    Fight pool;
    REQUIRE(pool.ctx().rule_center_.grant_anomaly_pool_mod(1,9088,[](BattleContext*,const std::vector<int>& base) {
        CHECK(base==std::vector<int>({5,1,2}),"exact equal-slot declared base pool, no stale tail values"); return base;
    })>0);
    choose(pool); before(pool); pool.ctx().seed_rng(2); pool.b->step(); exact(pool,picked(2)); finish(pool);
}
void t9083() {
    for (int side:{0,1}) for (int mode=0;mode<7;++mode) {
        Fight f(side,true,16168,37);
        if (mode==1) { f.b->pet(side).skills[0].must_hit=false; f.b->pet(side).skills[0].accuracy=0; }
        if (mode==2) REQUIRE(seal_skill(&f.ctx(),1-side,side,9088,true,true,1)>0);
        if (mode==3 || mode==4) hit_effect_invalid(&f.ctx(),1-side,mode==3?HitInvalidMode::kEffectsOnly:HitInvalidMode::kFullNull,1,false,9088);
        if (mode==5) REQUIRE(apply_anomaly_raw(&f.ctx(),side,6,4,side)==ApplyAnomalyResult::SUCCESS);
        choose(f,mode==6?1:0);
        if (mode==0) { before(f); f.ctx().seed_rng(1); f.b->step(); }
        finish(f);
        CHECK_EQ(events(f,EventType::EVENT_ANOMALY_APPLIED,-1,1-side),mode==0?1:0,"real positive vs miss/seal/effects-invalid/full-null/control/not-selected");
        declaration(f,37,mode==0?1:0); no_resident(f);
    }
}
void t9084() {
    for (int mode=0;mode<4;++mode) for (unsigned seed:{1u,2u,3u}) {
        Fight f; const int code=picked(seed); int h=0;
        if (mode==0 || mode==2) {
            h=f.ctx().grant_immunity(1,ImmunityType::ANOMALY,coverage_all(),std::uint64_t{1}<<code,8,0,false,EffectScope::ON_STAGE,2,9088);
            REQUIRE(h>0);
        }
        if (mode==1) REQUIRE(f.b->pet(1).resistance.setUncontrolSlot(0,code,100));
        if (mode==2) f.ctx().rule_center_.grant_reflect(1,-1,9088,1,1);
        if (mode==3) f.ctx().anomaly_conversion[1][code]=16;
        choose(f); before(f); f.ctx().seed_rng(seed); f.b->step(); exact(f,-1);
        CHECK_EQ(events(f,EventType::EVENT_ANOMALY_RESISTED,code),mode==1?1:0,"modern resistance only once, selected type only");
        CHECK_EQ(events(f,EventType::EVENT_ANOMALY_IMMUNED,code),mode==0 || mode==2?1:0,"modern immunity only once, no redraw to unprotected type");
        CHECK_EQ(f.ctx().rng().state(),mode==1?next(next(seed)):next(seed),"one pick plus only the formal resistance roll if present");
        if (h) {
            bool found=false; const auto full=Json::parse(f.b->dump());
            for (const auto& t:full.at("ruleTickets")) if (t.at("grantId")==h) { CHECK_EQ(t.at("counts"),1,"one counted immunity consumed"); found=true; }
            CHECK(found,"remaining protection visible in fullstate");
        }
        if (mode==1) CHECK(f.ctx().has_active_abnormal_status(1,21),"formal resistance creates immunity anomaly");
        if (mode==2) { exact(f,code,0); CHECK_EQ(events(f,EventType::EVENT_ANOMALY_APPLIED,code,0),1,"formal reflection once to actor"); }
        if (mode==3) CHECK(f.ctx().has_active_abnormal_status(1,16),"modern conversion not ancient bypass");
        finish(f);
    }
}
void t9085() {
    for (int rounds:{1,8}) {
        Fight f; const int code=picked(1);
        REQUIRE(apply_anomaly_raw(&f.ctx(),1,code,rounds,1)==ApplyAnomalyResult::SUCCESS);
        choose(f); before(f); f.ctx().seed_rng(1); f.b->step();
        CHECK_EQ(trio(f,1),1,"already selected type never redraws another anomaly");
        CHECK_EQ(f.ctx().get_abnormal_status_end_round(1,code)-f.ctx().roundCount,std::max(2,rounds),"same type extends but never shortens");
        CHECK_EQ(events(f,EventType::EVENT_ANOMALY_APPLIED),rounds<2?1:0,"same long type does not fabricate new application event");
        CHECK_EQ(f.ctx().rng().state(),next(1),"same existing type still only one pool draw"); finish(f);
    }
}
void t9086() {
    Fight f; choose(f); before(f); f.ctx().seed_rng(1); f.b->step(); exact(f,picked(1)); finish(f);
    const int code=picked(1); CHECK_EQ(cure_anomalies(&f.ctx(),1,&code,1),1,"formal cure before next independent action");
    choose(f,1); finish(f); CHECK_EQ(trio(f,1),0,"plain next attack has no596 callback");
    CHECK_EQ(events(f,EventType::EVENT_ANOMALY_APPLIED),0,"no resident reapplication"); no_resident(f);
    choose(f,-1); finish(f); CHECK_EQ(trio(f,1),0,"idle round has no596 callback");
    choose(f); before(f); f.ctx().seed_rng(2); f.b->step(); exact(f,picked(2)); finish(f); no_resident(f);
}
} // namespace
int main(int argc,char** argv) {
    REQUIRE(PetFactory::initialize_runtime_data()); sbs_srand(519);
    const std::array<std::pair<int,void(*)()>,7> cases{{{9080,&t9080},{9081,&t9081},{9082,&t9082},
        {9083,&t9083},{9084,&t9084},{9085,&t9085},{9086,&t9086}}};
    const int selected=argc==2?std::atoi(argv[1]):0;
    CHECK(selected==0 || (selected>=9080 && selected<=9086),"valid isolated semantic MUT subcase");
    for (const auto& [id,run]:cases) if (!selected || selected==id) { std::cout<<"[T"<<id<<"] BEGIN"<<std::endl; run(); std::cout<<"[T"<<id<<"] PASS"<<std::endl; }
    std::cout<<"scenario_9080_k519_random_trio_anomaly PASS"<<std::endl;
}
