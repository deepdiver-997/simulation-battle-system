// K518 / 9070：437，一个真实BattleFsm场景；只加载真实技能，不直调437、不写DB。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets ，2026-11-24只读双表/全载体核验。
// 三个纯链：13637=[1,-1]、14076=[1,-2]、14201=[5,-2]，逐技能页交叉核实防/防/命中。
// https://wiki.biligame.com/seer/技能:13637
// https://wiki.biligame.com/seer/技能:14076
// https://wiki.biligame.com/seer/技能:14201
// 官方码映射与六槽任意正等级门沿同构418；本体不是视图、面板、己方等级或指定槽正级。
// 〔源: resources/moves_lib/k431_duishou_tisheng_pool.cpp:133-151〕
// 〔源: include/fsm/battleContext.h:409-413〕
// 负增量走stat_drop，正增量走stat_change；事件/视图同步、免弱、附加禁令与下限采用内核契约。
// 〔源: include/plugin/core_api.h:77-84〕〔源: src/primitives/battle_primitives.cpp:107-123〕
// 〔源: src/primitives/battle_primitives.cpp:1753-1787〕
// 全部真实载体是攻击技，没有属性载体：封属/属性命中失效应不拦，不伪造属性437。
// 〔源: src/entities/skills.cpp:1255-1263〕〔源: src/entities/skills.cpp:1276-1289〕
// 参数覆盖与同链时序探针是显式受控实验，不宣称为新增官方载体或官方实盘验证。
#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <vector>
#include <entities/pet_factory.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"
using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
using Levels = std::array<std::array<int,6>,2>;
constexpr int kHp=12000, kPlain=10004, kKeep=-999;
int code_of(int move) { return move==14201 ? 5 : 1; }
int slot_of(int move) { return move==14201 ? 5 : 2; }
int delta_of(int move) { return move==13637 ? -1 : -2; }
Skills loaded(int move, int code=kKeep, int delta=kKeep, bool disabled=false) {
    if (code==kKeep && delta==kKeep && !disabled) return Skills(move);
    official_data::MonsterRecord probe;
    probe.id=43701; probe.name="K518 explicit fixture"; probe.learnable_moves.push_back({move,1});
    std::vector<EffectParamOverride> args;
    if (code!=kKeep) args.push_back({move,437,0,code});
    if (delta!=kKeep) args.push_back({move,437,1,delta});
    DisabledEffects off;
    if (disabled) off.skill_effects={437};
    return Skills(move,probe,args,off);
}
ElfPet carrier(int move,int speed,int code,int delta,bool disabled) {
    auto p=make_pet(43701,"K518",{move,kPlain,kPlain,kPlain,kPlain},speed,150,kHp);
    p.skills[0]=loaded(move,code,delta,disabled);
    for (auto& s:p.skills) { s.must_hit=true; s.critical_strike_rate=0; }
    return p;
}
struct Fight {
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    int side,move; bool first; std::size_t storage_slots;
    Fight(int s=0,bool f=true,int m=13637,int code=kKeep,int delta=kKeep,
          bool disabled=false,bool both=false) : side(s),move(m),first(f) {
        auto own=carrier(m,f?10000:100,code,delta,disabled);
        // 对照方用同一真实技能，正式禁用437但保留其真实基值先制（0/+1/+2）。
        // 因而速度才决定先后；不靠改Skills::priority伪造先制路由。
        auto foe=carrier(m,f?100:10000,kKeep,kKeep,!both);
        b=std::make_unique<ScenarioBattle>(make_party(s==0?own:foe),make_party(s==0?foe:own));
        b->start(); c().event_center_.set_delivery_sink(&events);
        storage_slots=c().plugin_storage.size();
    }
    BattleContext& c() { return b->ctx(); }
    ElfPet& p(int s) { return b->pet(s); }
    State effect_state() const { return first ? State::BATTLE_FIRST_SKILL_EFFECT : State::BATTLE_SECOND_SKILL_EFFECT; }
    void level(int target,int slot,int value) {
        (void)stat_change(&c(),target,slot,value-c().ability_levels[target][slot]);
        CHECK_EQ(c().ability_levels[target][slot],value,"正式原语铺设等级本体");
    }
    void at(State state) {
        for (int i=0;i<256 && b->state()!=state && b->state()!=State::FINISHED;++i) b->step();
        CHECK_EQ(b->state(),state,"有界真实FSM到达目标时点");
    }
    void begin(int own=0,int foe=0) {
        c().seed_rng(518);
        CHECK_EQ(c().rng().state(), 518u, "选择行动前设置对局随机种子");
        const int a=side==0?own:foe, d=side==1?own:foe;
        b->submit_operation(0,a<0?Action::NONE:Action::SELECT_SKILL,std::max(0,a));
        c().debug_step_mode=true;
        b->submit_operation(1,d<0?Action::NONE:Action::SELECT_SKILL,std::max(0,d));
        c().debug_step_mode=false;
    }
    void residue() {
        CHECK_EQ(c().plugin_storage.size(),storage_slots,"437不新增storage");
        for (const auto& w:c().event_center_.watchers())
            CHECK(w.second.source_effect_id!=437,"437不留下监听器");
    }
    void finish() {
        b->drive();
        CHECK_EQ(b->state(),State::OPERATION_CHOOSE_SKILL_MEDICAMENT,"整轮收尾回到输入");
        residue();
    }
};
Levels levels(BattleContext& c,bool view=false) {
    Levels out{};
    for (int s=0;s<2;++s) for (int i=0;i<6;++i)
        out[s][i]=view?c.ws.view_levels[s][i]:c.ability_levels[s][i];
    return out;
}
struct Shot {
    Levels before,after,after_attack,view_before,view_after;
    std::vector<BattleEvent> events;
    int owner_hp,owner_hp_after,foe_hp,foe_hp_after,foe_hp_attack;
    SkillExecResult result;
};
Shot execute(Fight& f) {
    CHECK_EQ(f.b->state(),f.effect_state(),"在真实技能效果节点执行，不直调被测函数");
    const int fs=f.first?f.side:1-f.side;
    CHECK_EQ(f.c().preemptive_right,fs==0?PreemptiveRight::SEER_ROBOT_1:PreemptiveRight::SEER_ROBOT_2,
             "实际先后手正确，包含真实+1/+2基值先制");
    Shot s{}; s.before=levels(f.c()); s.view_before=levels(f.c(),true);
    s.owner_hp=f.p(f.side).hp(); s.foe_hp=f.p(1-f.side).hp();
    f.events.clear(); f.b->step();
    s.after=levels(f.c()); s.view_after=levels(f.c(),true); s.events=f.events;
    s.owner_hp_after=f.p(f.side).hp(); s.foe_hp_after=f.p(1-f.side).hp();
    s.result=f.c().ws.skill_exec_result[f.side];
    f.b->step(); s.after_attack=levels(f.c()); s.foe_hp_attack=f.p(1-f.side).hp();
    f.residue(); return s;
}
Shot strike(Fight& f,int own=0,int foe=0) {
    f.begin(own,foe); f.at(f.effect_state()); return execute(f);
}
void expected(Fight& f,const Shot& s,int target_slot,int change) {
    const int target=1-f.side;
    for (int p=0;p<2;++p) for (int slot=0;slot<6;++slot) {
        const bool selected=p==target && slot==target_slot;
        const int want=s.before[p][slot]+(selected?change:0);
        CHECK_EQ(s.after[p][slot],want,"只改对手指定槽，符号/量精确且非触发槽不动");
        CHECK_EQ(s.after_attack[p][slot],want,"红伤阶段不重复执行或延迟等级变更");
        CHECK_EQ(s.view_after[p][slot],selected && change!=0 ? want : s.view_before[p][slot],
                 "正式等级原语同步目标视图，不裸写或改其他公式视图");
    }
    CHECK_EQ(s.owner_hp_after,s.owner_hp,"437不扣自身HP");
    CHECK_EQ(s.foe_hp_after,s.foe_hp,"437不把等级变化误做粉伤");
    int count=0;
    for (const auto& e:s.events) if (e.type==EventType::EVENT_STAT_CHANGED) {
        ++count; CHECK_EQ(e.target,target,"等级事件目标正确");
        CHECK_EQ(e.stat_index,target_slot,"等级事件槽位正确");
        CHECK_EQ(e.level_delta,change,"等级事件是实际有符号变化量");
        CHECK_EQ(e.level_after,s.before[target][target_slot]+change,"等级事件携带正确终值");
        CHECK_EQ(e.state,static_cast<int>(f.effect_state()),"正式事件在SKILL_EFFECT即时发生");
    }
    CHECK_EQ(count,change==0?0:1,"实际变化恰好一次事件，无变化不发假事件");
}
void carriers_and_gate() {
    for (int move:{13637,14076,14201}) {
        Skills skill(move);
        CHECK_EQ(skill.rawEffectRecords().size(),1u,"全部真实载体都只有437纯链");
        const auto& rec=skill.rawEffectRecords().front();
        CHECK_EQ(rec.effect_id,437,"载体加载真实437");
        CHECK(rec.args==std::vector<int>({code_of(move),delta_of(move)}),"双表正式切片/带符号参数");
        CHECK_EQ(skill.type,move==14201?SkillType::Special:SkillType::Physical,"真实物理/特殊类别不改成属性");
        CHECK_EQ(skill.priority,move==13637?0:(move==14076?1:2),"保留官方基值先制");
        for (int side:{0,1}) for (bool first:{true,false}) {
            for (int gate_slot=0;gate_slot<6;++gate_slot) {
                Fight f(side,first,move); f.level(1-side,gate_slot,2);
                auto s=strike(f); expected(f,s,slot_of(move),delta_of(move));
                CHECK_EQ(s.result,SkillExecResult::HIT,"单槽正级即开门，含命中");
                CHECK(s.foe_hp_attack<s.foe_hp_after,"攻击载体仍造成真实红伤"); f.finish();
            }
            for (int value:{-6,-1,0}) {
                Fight f(side,first,move);
                for (int i=0;i<6;++i) f.level(1-side,i,value);
                f.level(side,0,6);
                auto s=strike(f); expected(f,s,slot_of(move),0); f.finish();
            }
            // 一项正、其余负：门看任一正，不看等级代数和；指定槽自身为负也可继续降。
            Fight mixed(side,first,move);
            for (int i=0;i<6;++i) mixed.level(1-side,i,-3);
            mixed.level(1-side,3,1);
            auto s=strike(mixed); expected(mixed,s,slot_of(move),delta_of(move)); mixed.finish();
        }
    }
}
void mapping_and_signed_parameters() {
    // 明确的非官方参数覆盖实验：映射来自同构418，零/正增量来自正式有符号API契约。
    constexpr int map[6]={0,2,1,3,4,5};
    for (int side:{0,1}) for (int code=0;code<6;++code) {
        Fight f(side,true,13637,code,-1); f.level(1-side,(map[code]+1)%6,1);
        auto s=strike(f); expected(f,s,map[code],-1); f.finish();
    }
    for (int side:{0,1}) for (int delta:{-3,-2,-1,0,1,2}) {
        Fight f(side,false,13637,1,delta); f.level(1-side,3,1);
        auto s=strike(f); expected(f,s,2,delta); f.finish();
    }
    for (int move:{13637,14076,14201}) {
        Fight f(1,false,move,kKeep,kKeep,true); f.level(0,3,1);
        auto s=strike(f); expected(f,s,slot_of(move),0); f.finish();
    }
}
void body_and_view() {
    for (int side:{0,1}) for (int body:{0,1}) for (int view:{-6,0,6}) {
        Fight f(side); f.level(1-side,3,body); f.begin(); f.at(f.effect_state());
        f.c().ws.view_levels[1-side][3]=view;
        auto s=execute(f); expected(f,s,2,body>0?-1:0); f.finish();
    }
    for (int value:{1,2000}) {
        Fight f; f.p(1).numericalBase[NumericalPropertyIndex::DEFENSE]=value;
        auto s=strike(f); expected(f,s,2,0); f.finish();
    }
}
void formal_channel() {
    for (int move:{13637,14076,14201}) for (int side:{0,1}) for (bool first:{true,false}) {
        for (int initial:{-6,-5,-4,0,5,6}) {
            Fight f(side,first,move); f.level(1-side,3,1); f.level(1-side,slot_of(move),initial);
            auto s=strike(f); expected(f,s,slot_of(move),std::max(-6,initial+delta_of(move))-initial); f.finish();
        }
        for (int mode=0;mode<7;++mode) {
            Fight f(side,first,move); f.level(1-side,3,1); f.level(1-side,slot_of(move),2);
            if (mode<4) {
                const auto kind=mode<2?ImmunityType::STAT_DROP:(mode==2?ImmunityType::STAT_CLEAR:ImmunityType::STAT_BOOST);
                f.c().grant_immunity(mode==1?side:1-side,kind,coverage_all(),0,2,0,false,EffectScope::ON_STAGE,0,437);
            } else {
                const int actor=mode==5?1-side:side;
                const auto coverage=mode==6?state_coverage_bit(State::BATTLE_ROUND_END):coverage_all();
                f.c().rule_center_.grant_attach_ban(1-side,437,actor,RuleCenter::kAttachBanStatDrop,
                                                   coverage,2,f.c().roundCount);
            }
            auto s=strike(f);
            expected(f,s,slot_of(move),(mode==0 || mode==4)?0:delta_of(move));
            CHECK(s.foe_hp_attack<s.foe_hp_after,"免弱/附加禁令不取消真实红伤"); f.finish();
        }
    }
    Fight up(1,false,13637,1,2); up.level(0,3,1);
    up.c().grant_immunity(0,ImmunityType::STAT_BOOST,coverage_all(),0,2,0,false,EffectScope::ON_STAGE,0,437);
    auto s=strike(up); expected(up,s,2,0); up.finish();
    Fight allowed(0,true,13637,1,2); allowed.level(1,3,1);
    allowed.c().grant_immunity(1,ImmunityType::STAT_DROP,coverage_all(),0,2,0,false,EffectScope::ON_STAGE,0,437);
    s=strike(allowed); expected(allowed,s,2,2); allowed.finish();
}
void routing() {
    for (int move:{13637,14076,14201}) for (int side:{0,1}) for (bool first:{true,false})
        for (int mode=0;mode<10;++mode) {
        std::cout << "routing move=" << move << " side=" << side << " first=" << first << " mode=" << mode << '\n';
        Fight f(side,first,move); f.level(1-side,3,1);
        if (mode<=1) { f.p(side).skills[0].must_hit=mode==1; f.p(side).skills[0].accuracy=0; }
        if (mode==2 || mode==5 || mode==6)
            f.c().rule_center_.grant_seal(1-side,f.c().on_stage[1-side],437,side,
                mode==2?SealKind::SEAL_ATTACK:(mode==5?SealKind::SEAL_ATTRIBUTE:SealKind::SEAL_ATTRIBUTE_HIT),1,0,false);
        if (mode==3 || mode==4 || mode==7)
            f.c().rule_center_.grant_hit_invalid(1-side,f.c().on_stage[1-side],437,
                static_cast<int>(mode==4?HitInvalidMode::kFullNull:HitInvalidMode::kEffectsOnly),1,mode==7);
        if (mode==8) f.c().grant_immunity(1-side,ImmunityType::DAMAGE,coverage_all(),0,2,0,false,
                                        EffectScope::ON_STAGE,1,437);
        if (mode==9) f.p(1-side).shield_bank_.add(0,100000,437,0);
        auto s=strike(f);
        const bool invalid=mode==0 || mode==2, filtered=mode==3 || mode==4;
        expected(f,s,slot_of(move),invalid || filtered?0:delta_of(move));
        CHECK_EQ(s.result,invalid?SkillExecResult::SKILL_INVALID:SkillExecResult::HIT,
                 "真MISS/盔与仍HIT的效果失效分开；accuracy0+必中是假MISS夹具");
        if (filtered) CHECK(f.c().ws.hit_invalid_detected[side],"命中失效票实际消费，不是假覆盖");
        else CHECK(!f.c().ws.hit_invalid_detected[side],"属性命中失效不误拦真实攻击载体");
        if (invalid || mode==4 || mode==8 || mode==9)
            CHECK_EQ(s.foe_hp_attack,s.foe_hp_after,"真实无红伤/挡伤腿，不能靠HP没变假称MISS");
        else CHECK(s.foe_hp_attack<s.foe_hp_after,"合法命中仍造成红伤");
        f.finish();
    }
}
void actual_damage_view() {
    for (int move:{13637,14076,14201}) {
        Fight live(0,true,move),off(0,true,move,kKeep,kKeep,true);
        live.level(1,3,1); off.level(1,3,1);
        auto a=strike(live),b=strike(off);
        expected(live,a,slot_of(move),delta_of(move)); expected(off,b,slot_of(move),0);
        const int da=a.foe_hp_after-a.foe_hp_attack, db=b.foe_hp_after-b.foe_hp_attack;
        if (move==14201) CHECK_EQ(da,db,"命中等级下降不误当特防或增幅本刀伤害");
        else CHECK(da>db,"物防下降同步伤害视图，本刀真实伤害大于禁用对照");
        live.finish(); off.finish();
    }
}
void both_sides_and_lifetime() {
    for (int move:{13637,14076,14201}) for (int side:{0,1}) {
        Fight f(side,true,move,kKeep,kKeep,false,true);
        f.level(0,3,1); f.level(1,3,1);
        auto a=strike(f); expected(f,a,slot_of(move),delta_of(move));
        f.side=1-side; f.first=false; f.at(f.effect_state());
        auto b=execute(f); expected(f,b,slot_of(move),delta_of(move)); f.finish();
        CHECK(!f.c().has_round_effects(0) && !f.c().has_round_effects(1),"双侧无437回合窗口驻留");
    }
    for (int side:{0,1}) {
        Fight f(side); f.level(1-side,3,1);
        auto s=strike(f); expected(f,s,2,-1); f.finish();
        s=strike(f); expected(f,s,2,-1); f.finish();
        s=strike(f,1,1); expected(f,s,2,0); f.finish();
        f.level(1-side,3,0);
        s=strike(f); expected(f,s,2,0); f.finish();
        f.level(1-side,3,1);
        s=strike(f); expected(f,s,2,-1); f.finish();
        CHECK(!f.c().has_round_effects(side),"重施不挂窗口，普通技不继承437");
        // 真实主动换宠清等级；不把瞬时效果理解成跟随旧宠/跨场残留。
        f.b->submit_operation(0,side==0?Action::NONE:Action::CHOOSE_PET,side==0?0:1);
        f.b->submit_operation(1,side==1?Action::NONE:Action::CHOOSE_PET,side==1?0:1);
        f.finish();
        CHECK_EQ(f.c().on_stage[1-side],1,"真实换宠成功");
        for (int i=0;i<6;++i) CHECK_EQ(f.c().ability_levels[1-side][i],0,"换宠后六槽清零无437尾巴");
        s=strike(f); expected(f,s,2,0); f.finish();
    }
}
EffectResult gate_probe(BattleContext* c,const EffectArgs& a) {
    (void)stat_change(c,a.int_args[1],3,a.int_args[2]-c->ability_levels[a.int_args[1]][3]);
    return EffectResult::kOk;
}
void node_timing() {
    for (int side:{0,1}) for (bool before:{true,false}) for (int initial:{0,1}) {
        Fight f(side); f.level(1-side,3,initial);
        // 白盒注入改走 with_forked_body（P1 后体为共享不可变体；写时复制 = 旧逐实例语义）。
        f.p(side).skills[0].with_forked_body([&](SharedSkillBody& body){
            auto& chain=body.effectBranches[SkillExecResult::HIT];
            // 受控探针借既有4号标注，不新增注册点，只走正式等级原语。
            SkillEffectNode probe(Effect(4,0,0,0,EffectArgs(std::vector<int>{0,1,1-initial}),&gate_probe),
                                  State::BATTLE_FIRST_SKILL_EFFECT);
            if (before) chain.insert(chain.begin(),probe); else chain.push_back(probe);
        });
        auto s=strike(f);
        const int want=(before?1-initial:initial)>0?-1:0;
        CHECK_EQ(s.after[1-side][2],want,"437在自身节点采样门，不缓存选择期或链首状态");
        CHECK_EQ(s.after[1-side][3],1-initial,"前后探针确实改变另一槽");
        CHECK_EQ(s.view_after[1-side][2],want,"时序变化仍走正式视图同步");
        int count=0;
        for (const auto& e:s.events) if (e.type==EventType::EVENT_STAT_CHANGED && e.stat_index==2) {
            ++count; CHECK_EQ(e.target,1-side,"时序实验等级事件指向对手");
            CHECK_EQ(e.level_delta,want,"时序实验保留负增量");
        }
        CHECK_EQ(count,want==0?0:1,"先关门不触发，后开门不追补"); f.finish();
    }
}
} // namespace
int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    carriers_and_gate();
    mapping_and_signed_parameters();
    body_and_view();
    formal_channel();
    routing();
    actual_damage_view();
    both_sides_and_lifetime();
    node_timing();
    std::cout << "scenario_9070 K518 PASS\n";
    return 0;
}
