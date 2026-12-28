// K513 / 9026：1580真实BattleFsm独立场景；不直调被测函数、不写DB或私有storage。
// 数据 https://github.com/SeerAPI/seer-unity-assets ，2026-11-24本区只读核验。
// 门在本SKILL_EFFECT节点，严格hp*denom>max；实扣红伤恢复沿634/518生产先例建模，
// 不是官方实盘证明；同链夹具仅为时序/事件过滤实验，不冒充官方技能完整文案。
// 〔源: resources/moves_lib/lingchao_skills.cpp:87-102〕
// 〔源: resources/moves_lib/k470_attack_end_heal_and_hp_drain.cpp:327-349〕
// 〔源: resources/moves_lib/k498_damage_gate_stat.cpp:83-106〕
// 每例有正腿锁定MUT；仅以初始HP/数值/正式技能覆盖与原语设置对照。
#include <algorithm>
#include <array>
#include <climits>
#include <iostream>
#include <memory>
#include <vector>
#include <entities/pet_factory.h>
#include <plugin/core_api.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"
using namespace scenario;
namespace {
using Action=BattleFsm::ActionType;
constexpr int kHp=12000, kPure=37214, kHit=10004;
Skills loaded(int move,int denom=-999,int pct=-999,bool disabled=false) {
    if ((move!=34191 && move!=34253 && move!=37214)
        || (denom==-999 && pct==-999 && !disabled)) return Skills(move);
    official_data::MonsterRecord probe;
    probe.id=15801; probe.name="K513 explicit test carrier";
    probe.learnable_moves.push_back({move,1});
    std::vector<EffectParamOverride> p;
    if (denom!=-999) p.push_back({move,1580,0,denom});
    if (pct!=-999) p.push_back({move,1580,1,pct});
    DisabledEffects off;
    if (disabled) off.skill_effects={1580};
    return Skills(move,probe,p,off);
}
ElfPet carrier(int move,int speed,int denom=-999,int pct=-999,bool disabled=false) {
    auto p=make_pet(15801,"K513",{move,kHit,22685,26090,kHit},speed,200,kHp);
    p.skills[0]=loaded(move,denom,pct,disabled);
    for (auto& s:p.skills) {s.must_hit=1;s.accuracy=100;s.critical_strike_rate=0;}
    return p;
}
struct Fight {
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    int side; bool first; int move;
    Fight(int s=0,bool f=true,int m=kPure,int denom=-999,int pct=-999,
          bool disabled=false,bool mirror=false):side(s),first(f),move(m) {
        auto own=carrier(m,f?300:100,denom,pct,disabled);
        auto foe=carrier(mirror?m:(m==34191?10630:kHit),f?100:300,denom,pct,disabled);
        b=std::make_unique<ScenarioBattle>(make_party(s==0?own:foe),make_party(s==0?foe:own));
        b->start();
        c().event_center_.set_delivery_sink(&events);
        p(s).hp()=6000;
        p(1-s).hp()=9000;
    }
    BattleContext& c(){return b->ctx();}
    ElfPet& p(int s){return b->pet(s);}
    void at(State st){
        for(int i=0;i<256 && b->state()!=st && b->state()!=State::FINISHED;++i)b->step();
        CHECK_EQ(b->state(),st,"有界FSM精确停泊");
    }
    void begin(int own=0,int foe=-2){
        if(foe==-2)foe=first?-1:0;
        events.clear(); c().seed_rng(513);
        CHECK_EQ(c().rng().state(), 513u, "选择行动前设置对局随机种子");
        const int a=side==0?own:foe,d=side==1?own:foe;
        b->submit_operation(0,a<0?Action::NONE:Action::SELECT_SKILL,std::max(0,a));
        c().debug_step_mode=true;
        b->submit_operation(1,d<0?Action::NONE:Action::SELECT_SKILL,std::max(0,d));
        c().debug_step_mode=false;
    }
    void finish(){
        b->drive();
        CHECK_EQ(b->state(),State::OPERATION_CHOOSE_SKILL_MEDICAMENT,"一轮收尾回输入");
    }
};
int watches(Fight& f,int side=-1){
    int n=0;
    for(const auto& [id,w]:f.c().event_center_.watchers())
        if(w.source_effect_id==1580 && (side<0 || w.owner==side))++n;
    return n;
}
int heals(Fight& f,int side){
    int n=0;for(const auto& e:f.events)
        if(e.type==EventType::EVENT_HEAL_RESTORED && e.target==side)n+=e.amount;
    return n;
}
struct Shot {int pre=0,post_effect=0,post=0,own=0,own_after=0,raw=0,final=0,real=0,armed=0;
    SkillExecResult result=SkillExecResult::SKILL_INVALID;};
Shot strike(Fight& f,int own=0,int foe=-2){
    f.begin(own,foe);
    f.at(f.first?State::BATTLE_FIRST_SKILL_EFFECT:State::BATTLE_SECOND_SKILL_EFFECT);
    CHECK_EQ(f.c().preemptive_right,f.side==(f.first?0:1)?PreemptiveRight::SEER_ROBOT_1:
             PreemptiveRight::SEER_ROBOT_2,"真实先后手不是仅看速度");
    Shot s;s.pre=f.p(1-f.side).hp();s.own=f.p(f.side).hp();
    f.b->step();s.post_effect=f.p(1-f.side).hp();s.armed=watches(f,f.side);
    s.result=f.c().ws.skill_exec_result[f.side];
    f.b->step();s.post=f.p(1-f.side).hp();s.own_after=f.p(f.side).hp();
    s.raw=f.c().ws.raw_attack_damage[f.side];s.final=f.c().resolvedDamage.final;
    for(const auto& e:f.events)
        if(e.type==EventType::EVENT_TAKE_DAMAGE && e.actor==f.side && e.target==1-f.side
           && e.damage_kind==static_cast<int>(DamageKind::NORMAL)
           && e.state==static_cast<int>(f.first?State::BATTLE_FIRST_ATTACK_DAMAGE:
                                                   State::BATTLE_SECOND_ATTACK_DAMAGE))s.real+=e.amount;
    return s;
}
void expected(Fight& f,const Shot& s,int pct,bool gate=true,int mod=0,bool block=false){
    const int base=gate?s.real*pct/100:0;
    const int want=block?0:std::min(kHp-s.own,std::max(0,base*(100+mod)/100));
    CHECK_EQ(s.own_after-s.own,want,"按本次实扣×百分点，正式恢复修正与钳满");
    CHECK_EQ(heals(f,f.side),want,"真实恢复事件与HP收益一致");
    CHECK_EQ(s.real,s.post_effect-s.post,"攻击实扣与伤害事件快照一致");
}
void positive(){Fight f;auto s=strike(f);CHECK(s.real>0,"正腿真实攻击伤害非空");
    expected(f,s,100);CHECK(s.own_after>s.own,"MUT正腿必须真恢复");f.finish();}
// 仅用于真实FSM的受控时序夹具，调用正式伤害/恢复原语，不伪造BattleEvent。
EffectResult probe(BattleContext* c,const EffectArgs& a){
    const int own=a.int_args[0],target=a.int_args[1],mode=a.int_args[2],n=a.int_args[3];
    if(mode==0)(void)core_api().deal_pink_damage(c,target,n,DamageKind::FIXED,own);
    else if(mode==1)(void)core_api().deal_true_damage(c,target,n,own);
    else if(mode==2)deal_damage(c,target,n,DamageKind::ATTRIBUTE,own);
    else if(mode==3)deal_damage(c,own,n,DamageKind::NORMAL,target);
    else if(mode==4)deal_damage(c,own,n,DamageKind::NORMAL,own);
    else if(mode==5)deal_damage(c,target,n,DamageKind::NORMAL,own);
    else (void)core_api().heal_amount(c,target,n);
    return EffectResult::kOk;
}
void chain_probe(Fight& f,bool before,int mode,int amount){
    // 白盒注入改走 with_forked_body（P1 后体为共享不可变体；写时复制 = 旧逐实例语义）。
    f.p(f.side).skills[0].with_forked_body([&](SharedSkillBody& body){
        auto& nodes=body.effectBranches[SkillExecResult::HIT];
        SkillEffectNode n(Effect(1580,0,f.side,0,EffectArgs(std::vector<int>{0,1,mode,amount}),&probe),
                          State::BATTLE_FIRST_SKILL_EFFECT);
        if(before)nodes.insert(nodes.begin(),n);else nodes.push_back(n);
    });
}
void none_left(Fight& f){CHECK_EQ(watches(f),0,"本次监听已撤，非下次吸血窗口");}
} // namespace
int main(){
    REQUIRE(PetFactory::initialize_runtime_data());

    for(int side:{0,1})for(bool first:{true,false})for(bool before:{true,false})
        for(int mode:{0,1,2,5}){
        Fight f(side,first);chain_probe(f,before,mode,17);
        auto s=strike(f);CHECK_EQ(s.pre-s.post_effect,17,"同链异类伤害真实发生");
        expected(f,s,100);CHECK_EQ(s.own_after-s.own,s.real,"不吞事件/不把粉真属伤算作攻击吸血");
        f.finish();none_left(f);
    }
    // 同一攻击伤害时点、同一归因的异类伤害也不能偷吃本次红伤监听。
    for(int side:{0,1})for(bool first:{true,false})for(int mode:{0,1,2,3,4}){
        Fight f(side,first);f.begin();
        f.at(first?State::BATTLE_FIRST_SKILL_EFFECT:State::BATTLE_SECOND_SKILL_EFFECT);
        f.b->step();CHECK_EQ(watches(f,side),1,"红伤前已武装");
        const State st=first?State::BATTLE_FIRST_ATTACK_DAMAGE:State::BATTLE_SECOND_ATTACK_DAMAGE;
        Effect e(1580,0,side,0,EffectArgs(std::vector<int>{side,1-side,mode,17}),&probe);
        auto ce=std::make_unique<ContinuousEffect>(e,st,side,1,f.c().roundCount);
        ce->source_id_=1580;f.c().register_skill_effect(st,side,std::move(ce));
        const int before=f.p(side).hp(),target=f.p(1-side).hp();
        f.b->step();
        int real=0;
        for(const auto& ev:f.events)if(ev.type==EventType::EVENT_TAKE_DAMAGE && ev.actor==side
            && ev.target==1-side && ev.damage_kind==static_cast<int>(DamageKind::NORMAL)
            && ev.state==static_cast<int>(st))real+=ev.amount;
        CHECK(real>0,"异类伤害之后仍有真红伤");
        CHECK_EQ(target-f.p(1-side).hp(),real+(mode<3?17:0),"异类与红伤都真实落地");
        CHECK_EQ(f.p(side).hp()-before,real-(mode>=3?17:0),"同一时点异类伤/对方伤/自伤不抢基数");
        CHECK_EQ(heals(f,side),real,"只发一次真实红伤恢复事件");
        f.finish();none_left(f);
    }
    // 使用全官方载体触发兄弟真路径，1580不接管其收益。
    for(int side:{0,1}){
        Fight f(side,true,34191);REQUIRE(stat_change(&f.c(),1-side,0,1)==StatChangeResult::SUCCESS);
        auto s=strike(f);CHECK(f.p(side).shield_bank_.total()>0,"1012真实吸强后挂盾");
        expected(f,s,50);f.finish();none_left(f);
        Fight g(side,true,34253);g.begin(-1,3);g.finish();
        CHECK(g.c().has_round_effects(1-side),"913前置真实776窗");
        auto t=strike(g);CHECK(!g.c().has_round_effects(1-side),"913真实消窗不改变1580门");
        expected(g,t,50);g.finish();none_left(g);
    }

    std::cout<<"scenario_9026 K513 PASS\n";
    return 0;
}
