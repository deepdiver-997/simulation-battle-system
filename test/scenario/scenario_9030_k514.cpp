// K514 / 9030：1553真实双载体、真实FSM；不直接调用被测插件，不改数据库。
// 数据 https://github.com/SeerAPI/seer-unity-assets ，37200[2,30]，34033混链重复尾忽略。
// loader切片 〔源: src/db/official_data_repository.cpp:170-186〕
// 门采用SKILL_EFFECT快照，与1554互补；尚无官方时点实测，不把本测试当外部实证。
// 〔源: resources/moves_lib/k502_round_fixed_and_lowhp_immunity.cpp:90-103〕
// 〔源: resources/moves_lib/k470_attack_end_heal_and_hp_drain.cpp:95-107〕
// landed red读面、过滤后自拆及全盾清理沿518；伤害修正/抗性/护罩全用真实伤害流程。
// 〔源: resources/moves_lib/k498_damage_gate_stat.cpp:80-105〕
// 〔源: src/primitives/battle_primitives.cpp:992-1003〕
// 〔源: src/primitives/battle_primitives.cpp:1114-1120〕
// 分组 chains/gates/timing/pipeline/invalid/filter/lethal/lifecycle/mixed；默认全跑。
// 负测也配正控；低血截断用先注册的正式治疗观察器拉血，区分实扣与未截断final。
// 全盾在同一行动AFTER_ACTION后检查watcher数，不能靠回合末清理掩盖泄漏。
// clone：纯载体在出刀前后可克隆；全盾夹具在监听武装后走真实断回合原语。

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <entities/pet_factory.h>
#include <fsm/battle_clone.h>
#include <plugin/core_api.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
constexpr int kPure = 37200, kMixed = 34033, kHp = 20000;
struct Observation { int raw = -1, final = -1, hp = -1, calls = 0; State state = State::FINISHED; };
std::array<Observation, 2> seen{};
EffectResult observe(BattleContext* c, const EffectArgs& a) {
    const int s = a.int_args[0];
    auto& o = seen[s];
    o.raw = c->ws.raw_attack_damage[s]; o.final = c->resolvedDamage.final;
    o.hp = c->getPet(s).hp(); o.state = c->currentState; ++o.calls;
    return EffectResult::kOk;
}
int learner(int move) { return move == kMixed ? 4014 : 4618; }
ElfPet carrier(int move, int speed, int pct = -1, int den = 2) {
    auto p = make_pet(learner(move), "K514", {move,10004,20001,10013,10004}, speed,300,kHp);
    if (pct >= 0) {
        const auto m = official_data::OfficialDataStore::instance().repository().load_monster(learner(move));
        REQUIRE(m.has_value());
        p.skills[0] = Skills(move,*m,{{move,1553,0,den},{move,1553,1,pct}});
    }
    for (auto& s : p.skills) { s.must_hit = true; s.accuracy = 100; s.critical_strike_rate = 0; }
    return p;
}
struct Fight {
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    int owner; bool first;
    Fight(int side=0, bool early=true, int move=kPure, int pct=-1, int den=2)
        : owner(side), first(early) {
        const auto p = carrier(move,early?1000:10,pct,den);
        const auto q = carrier(kPure,early?10:1000);
        b = std::make_unique<ScenarioBattle>(make_party(side==0?p:q),make_party(side==0?q:p));
        b->start(); ctx().event_center_.set_delivery_sink(&events);
        for (int s:{0,1}) for (State st:{State::BATTLE_FIRST_AFTER_ACTION,State::BATTLE_SECOND_AFTER_ACTION}) {
            Effect e(0,0,s,-1,EffectArgs(std::vector<int>{s}),&observe);
            auto ce = std::make_unique<ContinuousEffect>(e,st,s,-1,ctx().roundCount);
            ctx().passive_effects.register_effect(st,s,std::move(ce),ctx().round_effect_valid_id[s]);
        }
    }
    BattleContext& ctx() { return b->ctx(); }
    ElfPet& pet(int s) { return b->pet(s); }
    State skill_state() const { return first?State::BATTLE_FIRST_SKILL_EFFECT:State::BATTLE_SECOND_SKILL_EFFECT; }
    State damage_state() const { return first?State::BATTLE_FIRST_ATTACK_DAMAGE:State::BATTLE_SECOND_ATTACK_DAMAGE; }
};
void choose(Fight& f, int own=0, int other=-1) {
    f.events.clear(); seen = {};
    const int a = f.owner==0?own:other, b = f.owner==1?own:other;
    f.b->submit_operation(0,a<0?Action::NONE:Action::SELECT_SKILL,std::max(0,a));
    f.b->submit_operation(1,b<0?Action::NONE:Action::SELECT_SKILL,std::max(0,b));
}
void turn(Fight& f, int own=0, int other=-1, bool complete=true) {
    sbs_srand(514);
    const int r=f.ctx().roundCount;
    choose(f,own,other); f.b->drive();
    if (complete) CHECK_EQ(f.ctx().roundCount,r+1,"FSM有界单回合");
}
std::vector<BattleEvent> damage_events(Fight& f, int side, DamageKind kind, bool attack=false) {
    std::vector<BattleEvent> out;
    for (const auto& e:f.events) {
        if (e.type!=EventType::EVENT_TAKE_DAMAGE || e.actor!=side || e.target!=1-side
            || e.damage_kind!=static_cast<int>(kind)) continue;
        if (attack && e.state!=static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE)
            && e.state!=static_cast<int>(State::BATTLE_SECOND_ATTACK_DAMAGE)) continue;
        out.push_back(e);
    }
    return out;
}
int sum(Fight& f, int side, DamageKind kind, bool attack=false) {
    int n=0; for (const auto& e:damage_events(f,side,kind,attack)) n+=e.amount; return n;
}
int red(Fight& f, int side=-1) { return sum(f,side<0?f.owner:side,DamageKind::NORMAL,true); }
int pink(Fight& f, int side=-1) { return sum(f,side<0?f.owner:side,DamageKind::PERCENT_VALUE); }
void ratio(Fight& f, int pct, bool gate=true, int side=-1) {
    if (side<0) side=f.owner;
    const auto r=damage_events(f,side,DamageKind::NORMAL,true);
    CHECK_EQ(r.size(),1U,"恰一笔本刀实际红伤");
    CHECK(r[0].amount>0,"红伤真实落血");
    const int want=gate?r[0].amount*pct/100:0;
    CHECK_EQ(pink(f,side),want,"1553附加量=实扣红伤乘行参");
    CHECK_EQ(damage_events(f,side,DamageKind::PERCENT_VALUE).size(),want>0?1U:0U,"最多一笔百分比粉伤");
    CHECK_EQ(sum(f,side,DamageKind::FIXED),0,"不冒充固定伤害");
}
void no_state(Fight& f, bool pure=true) {
    CHECK_EQ(f.ctx().event_center_.watch_count(EventType::EVENT_TAKE_DAMAGE),0,"无未消费伤害监听");
    const auto text=f.b->dump();
    std::size_t pos=0; int active=0;
    while ((pos=text.find("\"effectId\":1553,",pos))!=std::string::npos) {
        const auto end=text.find('}',pos); const auto item=text.substr(pos,end-pos); pos=end+1;
        if (item.find("\"isRoundEffect\":true")!=std::string::npos
            && item.find("\"actionOneShot\":false")!=std::string::npos
            && item.find("\"isExpired\":false")!=std::string::npos
            && item.find("\"invalidated\":false")!=std::string::npos) ++active;
    }
    CHECK_EQ(active,0,"1553没有驻留回合buff");
    CHECK(text.find("\"sourceEffectId\":1553")==std::string::npos,"1553不授规则票");
    if (pure) CHECK(f.ctx().plugin_storage.empty(),"纯链不建私有storage");
    for (int s:{0,1}) for (const auto& p:f.ctx().seerRobot[s].elfPets) {
        CHECK(p.on_stage_storage.empty() && p.soulmark_storage.empty(),"不留宠级storage");
        CHECK(p.marks.empty(),"不挂私有印记");
    }
}
// 夹具均在真实FSM桶中走正式原语，不调用1553、不手工emit事件。
// 0=自身治疗，1=自身真伤，2=增红，3=减红，4=对手固伤，5=对手真伤，
// 6=对手属性直伤，7=反向NORMAL，8=自身NORMAL，9=对手错时点NORMAL。
EffectResult prepare(BattleContext* c, const EffectArgs& a) {
    const int s=a.int_args[0], mode=a.int_args[1], n=a.int_args[2];
    if (mode==0) (void)core_api().heal_amount(c,s,n);
    if (mode==1) (void)core_api().deal_true_damage(c,s,n,s);
    if (mode==2) c->ws.damage_add_pct[s]+=n;
    if (mode==3) c->ws.damage_reduce_flat[1-s][0]+=n;
    if (mode==4) (void)core_api().deal_pink_damage(c,1-s,n,DamageKind::FIXED,s);
    if (mode==5) (void)core_api().deal_true_damage(c,1-s,n,s);
    if (mode==6) deal_damage(c,1-s,n,DamageKind::ATTRIBUTE,s);
    if (mode==7) deal_damage(c,s,n,DamageKind::NORMAL,1-s);
    if (mode==8) deal_damage(c,s,n,DamageKind::NORMAL,s);
    if (mode==9) deal_damage(c,1-s,n,DamageKind::NORMAL,s);
    return EffectResult::kOk;
}
void hook(Fight& f, int mode, int n, State st, bool before=false) {
    Effect e(0,0,f.owner,0,EffectArgs(std::vector<int>{f.owner,mode,n}),&prepare);
    auto ce=std::make_unique<ContinuousEffect>(e,st,f.owner,1,f.ctx().roundCount);
    if (before) f.ctx().register_skill_effect(st,f.owner,std::move(ce));
    else f.ctx().passive_effects.register_effect(st,f.owner,std::move(ce),f.ctx().round_effect_valid_id[f.owner]);
}
void reach(Fight& f, State st) {
    for (int i=0;i<120 && f.b->state()!=st && f.b->state()!=State::FINISHED;++i) f.b->step();
    CHECK_EQ(f.b->state(),st,"有界单步到目标时点");
}
void choose_stepped(Fight& f) {
    sbs_srand(514); f.ctx().debug_step_mode=true; choose(f); f.ctx().debug_step_mode=false;
}
void chains() {
    auto& repo=official_data::OfficialDataStore::instance().repository();
    const std::vector<std::pair<int,std::vector<std::pair<int,std::vector<int>>>>> all={
        {kPure,{{1553,{2,30}}}}, {kMixed,{{828,{}},{1553,{2,100}},{1554,{2,15,1}}}}
    };
    for (const auto& [move,want]:all) {
        const auto got=repo.load_skill_effects(move);
        CHECK_EQ(got.size(),want.size(),"完整真实载体链长");
        for (std::size_t i=0;i<want.size();++i) {
            CHECK_EQ(got[i].effect_id,want[i].first,"完整链顺序");
            CHECK(got[i].args==want[i].second,"按双表切片，混链重复尾不拼接");
            CHECK_EQ(got[i].arg_count,got[i].effect_args_num,"两表本族及兄弟参数数一致");
        }
    }
    Fight f; turn(f); ratio(f,30); no_state(f);
}
void gates() {
    for (int side:{0,1}) for (bool first:{true,false}) for (int den:{2,3,5}) for (int delta:{-1,0,1}) {
        Fight f(side,first,kPure,30,den);
        const int hp=kHp/den+delta; f.pet(side).hp()=hp;
        turn(f); ratio(f,30,static_cast<long long>(hp)*den>kHp);
        CHECK_EQ(damage_events(f,side,DamageKind::NORMAL,true)[0].state,static_cast<int>(f.damage_state()),"双方先后手真实攻击时点");
        CHECK_EQ(f.pet(side).hp(),hp,"无自耗/无额外治疗");
        CHECK_EQ(f.pet(1-side).hp(),kHp-red(f)-pink(f),"总掉血仅红+百分比粉");
        no_state(f);
    }
    for (int pct:{0,1,30,50,100,250}) {
        Fight f(0,true,kPure,pct); turn(f); ratio(f,pct); no_state(f);
    }
    // 除数1即要求高于满血，满血不触发；防忽略分母/写死半血。
    Fight full(0,true,kPure,30,1); turn(full); ratio(full,30,false);
}
void timing() {
    for (int side:{0,1}) for (bool first:{true,false}) for (bool before:{true,false}) for (bool gain:{true,false}) {
        Fight f(side,first);
        f.pet(side).hp()=kHp/2+(gain?0:1);
        hook(f,gain?0:1,1,f.skill_state(),before);
        turn(f); ratio(f,30,before?gain:!gain);
        CHECK_EQ(f.pet(side).hp(),kHp/2+(gain?1:0),"跨门夹具真实改体力");
        no_state(f);
    }
    for (int side:{0,1}) {
        Fight f(side,false); f.pet(side).hp()=kHp/2+1;
        turn(f,0,1); ratio(f,30,false);
        CHECK(f.pet(side).hp()<kHp/2,"先手对手真正打穿门，后手不沿选择时旧HP");
    }
}
void pipeline() {
    Fight base; turn(base); const int d=red(base); ratio(base,30);
    for (int side:{0,1}) for (int mode=0;mode<5;++mode) {
        Fight f(side);
        if (mode==0) f.pet(1-side).shield_bank_.add(0,80,1553,0);
        if (mode==1) hook(f,2,50,f.skill_state());
        if (mode==2) hook(f,3,80,f.skill_state());
        if (mode==3) {hook(f,2,50,f.skill_state()); hook(f,3,80,f.skill_state()); f.pet(1-side).shield_bank_.add(0,30,1553,0);}
        if (mode==4) f.pet(1-side).shield_bank_.add(0,d-1,1553,0);
        turn(f); ratio(f,30);
        CHECK(seen[side].raw>0,"原始台账非空");
        CHECK(seen[side].raw!=red(f),"基数区分raw与实际扣血");
        if (mode==0 || mode==3 || mode==4) CHECK(seen[side].final>red(f),"盾后实扣不等于管线final");
        if (mode==4) {CHECK_EQ(red(f),1,"仅落血1"); CHECK_EQ(pink(f),0,"乘比例取整0不造零伤事件");}
        CHECK_EQ(f.pet(1-side).hp(),kHp-red(f)-pink(f),"修正后伤害各记一遍"); no_state(f);
    }
    for (int side:{0,1}) for (int mode=0;mode<6;++mode) {
        Fight f(side);
        int resist=0, reduce=0, hood=0;
        if (mode==0) f.pet(1-side).damage_resist.fixed_pct=100;
        if (mode==1) resist=35;
        if (mode==2) resist=100;
        if (mode==3) {resist=35;reduce=20;hood=7;}
        if (mode==4) hood=1000;
        if (mode==5) f.ctx().grant_immunity(1-side,ImmunityType::PINK_DAMAGE,coverage_all(),0,0,0,false,EffectScope::ON_STAGE,1,0);
        f.pet(1-side).damage_resist.percent_pct=resist; f.ctx().sync_damage_resist_view(1-side);
        f.ctx().pink_reduce_pct[1-side]=reduce;
        if (hood) f.pet(1-side).hood_bank_.add(0,hood,1553,0);
        turn(f);
        int want=red(f)*30/100; want-=want*resist/100; want-=want*reduce/100;
        want=std::max(0,want-hood); if (mode==5) want=0;
        CHECK(red(f)>0,"抗粉不影响红伤"); CHECK_EQ(pink(f),want,"正式百分比抗性/减粉/护罩/免粉");
        CHECK_EQ(f.pet(1-side).hp(),kHp-red(f)-want,"粉伤落血守恒");
        CHECK_EQ(sum(f,side,DamageKind::FIXED),0,"固伤档独立"); no_state(f);
    }
}
void invalid() {
    for (int side:{0,1}) for (bool first:{true,false}) for (int mode=0;mode<7;++mode) {
        Fight f(side,first);
        if (mode==0 || mode==1) { f.pet(side).skills[0].accuracy=0; f.pet(side).skills[0].must_hit=mode==1; }
        if (mode==2) core_api().hit_effect_invalid(&f.ctx(),1-side,HitInvalidMode::kEffectsOnly,1,false,side);
        if (mode==3) core_api().hit_effect_invalid(&f.ctx(),1-side,HitInvalidMode::kFullNull,1,false,side);
        if (mode==4) (void)core_api().seal_skill(&f.ctx(),1-side,side,1553,false,true,1,0,false,-1,EffectScope::ON_STAGE,false,100,false);
        if (mode==5) REQUIRE(apply_anomaly_raw(&f.ctx(),side,6,1,1-side)==ApplyAnomalyResult::SUCCESS);
        if (mode==6) f.pet(side).skills[0].type=SkillType::Attribute;
        turn(f);
        if (mode==1) ratio(f,30); // accuracy0但必中：不是“真miss”
        else {CHECK_EQ(pink(f),0,"未命中/无效/无攻击不武装追伤"); CHECK_EQ(red(f)>0,mode==2,"命中效果失效与伤害无效严格区分");}
        no_state(f);
    }
    Fight none; turn(none,-1); CHECK_EQ(pink(none),0,"未出手无追伤"); no_state(none);
}
void filter() {
    for (int mode:{4,5,6,7,8,9}) for (int side:{0,1}) {
        Fight f(side);
        hook(f,mode,31,f.skill_state()); turn(f);
        const int r=red(f);
        CHECK(r>0,"本刀红伤仍真实落地"); CHECK_EQ(pink(f),r*30/100,"异类/错时点/反向/自伤不消费监听或混入基数");
        CHECK_EQ(damage_events(f,side,DamageKind::PERCENT_VALUE).size(),1U,"无二次追伤");
        if (mode==9) CHECK_EQ(sum(f,side,DamageKind::NORMAL)-r,31,"错时点红伤确实存在");
        if (mode==4) CHECK_EQ(sum(f,side,DamageKind::FIXED),31,"早到固伤真实存在");
        no_state(f);
    }
    for (int mode:{4,5,6}) for (int side:{0,1}) {
        Fight f(side); hook(f,mode,31,f.damage_state()); turn(f);
        CHECK(red(f)>0,"同攻击时点仍有真正红伤");
        CHECK_EQ(pink(f),red(f)*30/100,"同攻击时点异类伤害必须按kind过滤");
        CHECK_EQ(damage_events(f,side,DamageKind::PERCENT_VALUE).size(),1U,"同攻击时点仍只追一次");
        no_state(f);
    }
    for (int mode:{7,8}) {
        Fight f; hook(f,mode,17,f.damage_state()); turn(f); ratio(f,30); no_state(f);
    }
}
void lethal() {
    // 先于1553的TAKE_DAMAGE观察器用正式治疗拉血，令低血实扣可与raw/final差分。
    for (int side:{0,1}) {
        Fight f(side); f.pet(1-side).hp()=37;
        f.ctx().event_center_.register_watcher(EventType::EVENT_TAKE_DAMAGE,1-side,0,1,true,
            [side](BattleContext* c,const BattleEvent& e) {
                if (e.actor==side && e.target==1-side && e.damage_kind==static_cast<int>(DamageKind::NORMAL))
                    (void)core_api().heal_amount(c,1-side,1000);
            },WatcherScope::ON_STAGE,f.ctx().watcher_valid_id[1-side]);
        turn(f); CHECK_EQ(red(f),37,"超杀红伤实际扣血截到37"); ratio(f,30);
        CHECK(seen[side].raw>37 && seen[side].final>37,"低血截断区别两个非实扣面");
        CHECK_EQ(f.pet(1-side).hp(),1000-11,"拉血后只追加37的30%=11"); no_state(f);
    }
    Fight sample; turn(sample); const int d=red(sample);
    for (bool by_pink:{false,true}) {
        Fight f; f.pet(1).hp()=by_pink?d+5:5; turn(f,0,-1,false);
        CHECK_EQ(f.pet(1).hp(),0,"正式伤害流程致死"); CHECK_EQ(pink(f),by_pink?5:0,"粉伤自身截断，红伤已致死不补刀");
        int exhausted=0;
        for (const auto& e:f.events) if (e.type==EventType::EVENT_HP_EXHAUSTED && e.target==1) {
            ++exhausted; CHECK_EQ(e.actor,0,"致死来源不丢失");
            CHECK_EQ(e.damage_kind,static_cast<int>(by_pink?DamageKind::PERCENT_VALUE:DamageKind::NORMAL),"致死类型正确");
        }
        CHECK_EQ(exhausted,1,"不额外触发零血检测"); no_state(f);
    }
}
void lifecycle() {
    for (int side:{0,1}) for (bool first:{true,false}) for (int block:{0,1,2}) {
        Fight f(side,first);
        if (block==1) f.pet(1-side).shield_bank_.add(0,10000,1553,0);
        if (block==2) f.ctx().grant_immunity(1-side,ImmunityType::DAMAGE,coverage_all(),0,0,0,false,EffectScope::ON_STAGE,1,0);
        choose_stepped(f); reach(f,f.damage_state());
        CHECK_EQ(f.ctx().event_center_.watch_count(EventType::EVENT_TAKE_DAMAGE),1,"在途监听已武装");
        const auto full=f.b->dump();
        CHECK(full.find("\"effectId\":1553,")!=std::string::npos,"fullstate在途桥可见1553");
        CHECK(full.find("\"actionOneShot\":true")!=std::string::npos,"在途桥为一次性");
        f.b->step();
        CHECK_EQ(f.ctx().event_center_.watch_count(EventType::EVENT_TAKE_DAMAGE),block?1:0,"有实伤即自拆，全挡待桥清理");
        f.b->step();
        CHECK_EQ(f.ctx().event_center_.watch_count(EventType::EVENT_TAKE_DAMAGE),0,"同一行动AFTER_ACTION清理，不能等回合末");
        CHECK_EQ(f.ctx().roundCount,0,"清理未借回合推进"); f.b->drive();
        if (block) {CHECK_EQ(red(f),0,"全挡没有实伤");CHECK_EQ(pink(f),0,"全挡没有附加粉伤");}
        else ratio(f,30);
        no_state(f); f.pet(1-side).shield_bank_.clear();
        turn(f); ratio(f,30); no_state(f);
        turn(f,1); CHECK_EQ(pink(f),0,"下次普通技能不复用1553"); no_state(f);
    }
    for (bool first:{true,false}) {
        Fight f(0,first); turn(f,0,0); ratio(f,30,true,0); ratio(f,30,true,1); no_state(f);
    }
    Fight f; turn(f); ratio(f,30);
    for (int slot:{1,0}) {
        f.b->submit_operation(0,Action::CHOOSE_PET,slot); f.b->submit_operation(1,Action::NONE,0); f.b->drive();
        CHECK_EQ(f.ctx().on_stage[0],slot,"真实换宠及回场"); no_state(f);
        turn(f,1); CHECK_EQ(pink(f),0,"换宠/回场无陈旧监听"); no_state(f);
    }
    turn(f); ratio(f,30); no_state(f);
}
void mixed() {
    for (int side:{0,1}) for (bool first:{true,false}) for (int delta:{-1,0,1}) {
        Fight f(side,first,kMixed); f.pet(side).hp()=kHp/2+delta;
        turn(f); ratio(f,100,delta>0);
        CHECK_EQ(f.ctx().has_active_abnormal_status(side,15),delta<0,"混链1554低体冰封腿不丢失");
        CHECK_EQ(f.ctx().is_immune(side,ImmunityType::DAMAGE,State::BATTLE_FIRST_ATTACK_DAMAGE),delta<0,"1554次数免伤兄弟独立");
        CHECK_EQ(damage_events(f,side,DamageKind::NORMAL,true)[0].state,static_cast<int>(f.damage_state()),"混链双侧先后手");
        no_state(f,false);
    }
    Fight prio(0,false,kMixed); prio.ctx().ability_levels[0][0]=1; prio.ctx().ws.view_levels[0][0]=1;
    // 828首用不加先制是既有已记档偏差；本单只保留，不修其路由。
    // 〔源: resources/moves_lib/e_priority.cpp:9-17〕
    turn(prio); ratio(prio,100);
    CHECK_EQ(damage_events(prio,0,DamageKind::NORMAL,true)[0].state,static_cast<int>(State::BATTLE_SECOND_ATTACK_DAMAGE),"828首用既有延迟不冒称修复");
    turn(prio); ratio(prio,100);
    CHECK_EQ(damage_events(prio,0,DamageKind::NORMAL,true)[0].state,static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE),"828第二次条件先制兄弟真实保留");
    no_state(prio,false);
}
void clone_lifecycle() {
    struct Control final : StubControlBlock, BattleCloneControl {
        bool clone_source_certified(const BattleContext& c, const BattleFsm& f) const noexcept override {
            return c.control_block_ == this && c.m_fsm == &f;
        }
    } control;
    // 唯一非空技能是数据库装配的 37200；不用外部事件 sink 或未审计观察器。
    auto attacker = carrier(kPure, 1000);
    auto defender = carrier(kPure, 10);
    const Skills blank(Skills::EmptyPetTag{});
    std::fill(attacker.skills.begin() + 1, attacker.skills.end(), blank);
    defender.skills.fill(blank);
    const SeerRobot robots[2]{SeerRobot(make_party(attacker)), SeerRobot(make_party(defender))};
    BattleContext root(&control, robots, false, 514u);
    BattleFsm fsm(false);
    root.enable_tape(true);
    fsm.run(&root);
    REQUIRE(root.need_input());

    for (bool absorbed : {false, true}) {
        std::string error;
        std::unique_ptr<BattleCloneBranch> branch;
        {
            std::lock_guard lock(root.run_mutex);
            branch = BattleClone::owned_at_decision(root, error);
        }
        CHECK(branch != nullptr, error);
        auto& ctx = branch->context();
        using CloneAction = BattleCloneAction;
        if (absorbed) ctx.getPet(1).shield_bank_.add(0, 10000, 1553, 0);
        for (const auto& result : {branch->step(0, CloneAction::SelectSkill),
                                   branch->step(1, CloneAction::Skip)}) {
            CHECK(result.ok, result.error);
        }
        for (int i = 0; i < 24 && ctx.currentState != State::BATTLE_FIRST_ATTACK_DAMAGE; ++i) {
            const auto result = branch->step();
            CHECK(result.ok, result.error);
        }
        CHECK_EQ(ctx.currentState, State::BATTLE_FIRST_ATTACK_DAMAGE, "真实 FSM 走到在途监听窗口");
        const auto& watchers = ctx.event_center_.watchers();
        CHECK(watchers.size() == 1 && watchers.begin()->second.source_effect_id == 1553
                  && watchers.begin()->second.clone_copyable, "1553 在途监听已审计");
        if (absorbed) {
            // 先给施放方真正可断的回合封属票；全盾无 TAKE_DAMAGE，只能靠行动桥注销。
            REQUIRE(seal_skill(&ctx, 0, 1, 0, true, false, 0, 2) > 0);
            const int epoch = ctx.round_effect_valid_id[0];
            CHECK_EQ(break_round_effects(&ctx, 0), BreakResult::SUCCESS, "真实断回合成功");
            CHECK_EQ(ctx.round_effect_valid_id[0], epoch + 1, "断回合确实切换技能桶代际");
        }
        const auto damage = branch->step();
        CHECK(damage.ok, damage.error);
        CHECK_EQ(ctx.currentState, State::BATTLE_FIRST_AFTER_ACTION, "只执行攻击伤害结算");
        CHECK_EQ(watchers.size(), absorbed ? 1U : 0U, "全盾时监听留待行动桥注销");
        const auto after = branch->step();
        CHECK(after.ok, after.error);
        CHECK(watchers.empty() && ctx.skills_effects.empty_at(State::BATTLE_FIRST_AFTER_ACTION, 0)
                  && ctx.skills_effects.empty_at(State::BATTLE_SECOND_AFTER_ACTION, 0),
              "同一行动后物理清理监听和桥；断回合不能跳过清理");
        CHECK_EQ(ctx.roundCount, 0, "清理未借回合推进");
        const auto run = branch->run();
        CHECK(run.ok, run.error);
        CHECK(ctx.roundCount == 1 && ctx.need_input(), "出刀后到下一次合法克隆停点");

        int landed = 0, percent = 0;
        for (const auto& sample : ctx.tape_.samples()) for (const auto& event : sample.events) {
            if (event.type != EventType::EVENT_TAKE_DAMAGE || event.actor != 0 || event.target != 1) continue;
            if (event.damage_kind == static_cast<int>(DamageKind::NORMAL)) landed += event.amount;
            if (event.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE)) percent += event.amount;
        }
        CHECK_EQ(landed > 0, !absorbed, "正常与全盾对照的实扣红伤");
        CHECK_EQ(percent > 0, !absorbed, "正常追伤确实落地，全盾无追伤");
        CHECK_EQ(percent, landed * 30 / 100, "克隆后保留纯链 30% 追伤比例");
        auto checkpoint = branch->clone(error);
        CHECK(checkpoint != nullptr, error);
        CHECK_EQ(checkpoint->context().getPet(1).hp(), kHp - landed - percent, "出刀后克隆保留实际血量");
        CHECK(root.roundCount == 0 && root.getPet(1).hp() == kHp, "分支未改写源对局");
    }
}
} // namespace
int main(int argc,char** argv) {
    if (!PetFactory::initialize_runtime_data()) return 1;
    sbs_srand(514); const std::string group=argc>1?argv[1]:"all";
    if (group=="all" || group=="chains") chains();
    if (group=="all" || group=="gates") gates();
    if (group=="all" || group=="timing") timing();
    if (group=="all" || group=="pipeline") pipeline();
    if (group=="all" || group=="invalid") invalid();
    if (group=="all" || group=="filter") filter();
    if (group=="all" || group=="lethal") lethal();
    if (group=="all" || group=="lifecycle") lifecycle();
    if (group=="all" || group=="mixed") mixed();
    if (group=="all" || group=="clone") clone_lifecycle();
    const int n=g_scenario_checks; CHECK(n>0,"非空测试分组");
    std::cout<<"scenario_9030_k514 PASS group="<<group<<'\n'; return 0;
}
