// K510 / 8990：1982三真实载体，BattleFsm选技；逐槽本体等值、即时采样、独立红伤倍率。
// 模板与双表切片来源 https://github.com/SeerAPI/seer-unity-assets （本区只读SQLite）。
// 36588纯链；36928后1177自强翻倍/1225吸取；38395后1133等值固伤/1145双方全强。
// “相同”沿1133逐槽本体（含命中），不是都零、总和、符号或当前数值属性。
// 〔源: resources/moves_lib/d5_D8.cpp:37-47〕
// 读面隔离夹具只在真实FSM桶前改变公式view，明确不是声称三实载存在改视图同链。
// 〔源: include/fsm/battleWorkspace.h:308-310〕
// 独立翻倍证据：社区 https://www.bilibili.com/opus/929069905120067602 §3；
// 在树921武装一次DETECT倍伤先例，而非仅凭“无额外”就把翻倍并入AMP+100。
// 〔源: resources/moves_lib/j_prob_mult_seal_attr.cpp:72-90〕
// +50通用AMP并存差分：floor(raw*1.5)*2，不是floor(raw*2.5)；真实776窗另验4*raw。
// 776本身的旧+100实现只作为既有增伤来源，本单不替它改口径。
// 〔源: resources/moves_lib/round_window.cpp:142-156〕
// 精确相位沿在树倍伤兼容：DETECT攻方桶、AMP类别；普通防御不被绕过，粉伤不进此管线。
// 无1982专属官方叠层/锁伤时点对拍，不宣称所有复杂组合最终实扣精确×2。
// raw台账在管线之前，配对普通攻击/命中槽差分另锁威力及裸伤未被伪造。
// 〔源: src/fsm/battleFsm.cpp:1018-1029〕

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <vector>
#include <entities/pet_factory.h>
#include <fsm/local_battle_control.h>
#include <plugin/core_api.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
using Levels = std::array<int,6>;
constexpr int kHp=1000000;
constexpr int kPure=36588, kHit=10004, kSpeed=20017, kWindow=18105;
int learner(int move) {
    switch (move) {
        case 36588:return 4505;
        case 36928:return 4568;
        case 38395:return 4904;
        default:std::abort();
    }
}
ElfPet carrier(int move,int speed) {
    auto p=make_pet(learner(move),"K510-1982",{move,kHit,kSpeed,kWindow,kHit},speed,100,kHp);
    const auto m=official_data::OfficialDataStore::instance().repository().load_monster(learner(move));
    REQUIRE(m.has_value());
    p.skills[0]=Skills(move,*m); // 真可学性构造，不手改目标效果列表/函数指针。
    for (auto& s:p.skills) {s.must_hit=1;s.critical_strike_rate=0;}
    return p;
}
struct Fight {
    int side,move;
    bool first;
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    Fight(int mid=kPure,int owner=0,bool own_first=true):side(owner),move(mid),first(own_first) {
        auto p=carrier(move,first?10000:10);
        auto q=make_pet(1,"K510-control",{kHit,kHit,kSpeed,kWindow,kHit},first?10:10000,80,kHp);
        for (auto& s:q.skills) {s.must_hit=1;s.critical_strike_rate=0;}
        b=std::make_unique<ScenarioBattle>(make_party(side==0?p:q),make_party(side==0?q:p));
        b->start(); ctx().event_center_.set_delivery_sink(&events);
    }
    BattleContext& ctx() {return b->ctx();}
    void levels(const Levels& own,const Levels& foe) {
        for(int slot=0;slot<6;++slot) {
            for(int who:{side,1-side}) {
                const int want=(who==side?own:foe)[slot];
                const int delta=want-ctx().ability_levels[who][slot];
                if(delta) REQUIRE(stat_change(&ctx(),who,slot,delta)==StatChangeResult::SUCCESS);
                CHECK_EQ(ctx().ability_levels[who][slot],want,"等级夹具经正式原语逐槽落地");
            }
        }
    }
    void clear() {
        ctx().event_center_.drain(&ctx(),ctx().roundCount,ctx().watcher_valid_id);
        events.clear();
    }
    int damage(int target,DamageKind kind) const {
        int n=0;
        for(const auto& e:events) if(e.type==EventType::EVENT_TAKE_DAMAGE && e.target==target
            && e.damage_kind==static_cast<int>(kind)) n+=e.amount;
        return n;
    }
    void submit(int own,int foe) {
        b->submit_operation(side,own<0?Action::NONE:Action::SELECT_SKILL,std::max(own,0));
        b->submit_operation(1-side,foe<0?Action::NONE:Action::SELECT_SKILL,std::max(foe,0));
    }
    void turn(int own=0,int foe=-1) {
        clear(); const int r=ctx().roundCount;submit(own,foe);b->drive();
        CHECK_EQ(ctx().roundCount,r+1,"有界完成真实FSM一轮");
    }
    void pause(int own=0,int foe=-1) {
        clear();ctx().debug_step_mode=true;submit(own,foe);ctx().debug_step_mode=false;
        const State stop=first?State::BATTLE_FIRST_SKILL_EFFECT:State::BATTLE_SECOND_SKILL_EFFECT;
        for(int i=0;i<180 && b->state()!=stop;++i) b->step();
        CHECK_EQ(b->state(),stop,"停泊本侧真实SKILL_EFFECT桶前");
        CHECK_EQ(damage(1-side,DamageKind::NORMAL),0,"1982桶前未结算本次红伤");
    }
    void finish(bool equal,int amp=0,const std::array<int,4>& extras={}) {
        const int power=ctx().ws.skill_power_view[side].value;
        const bool rewritten=ctx().ws.skill_power_view[side].rewritten;
        const auto rng=sbs_rand_state();
        b->step(); // 实际目标技能整个命中效果链；1982不直调。
        CHECK_EQ(ctx().ws.skill_power_view[side].value,power,"攻击翻倍不改威力值");
        CHECK_EQ(ctx().ws.skill_power_view[side].rewritten,rewritten,"攻击翻倍不设变威力标志");
        CHECK_EQ(ctx().ws.damage_add_pct[side],amp,"独立倍率不并入通用AMP百分比");
        for(int i=0;i<4;++i) CHECK_EQ(ctx().ws.damage_add_extra_mul[side][i],extras[i],"不挤占extra四槽");
        CHECK_EQ(sbs_rand_state(),rng,"1982及此三链不额外消耗随机");
        CHECK_EQ(damage(1-side,DamageKind::NORMAL),0,"SKILL_EFFECT仅采样/武装，不提前红伤");
        b->drive();
        const int raw=ctx().ws.raw_attack_damage[side];
        CHECK(raw>0,"真实公式红伤台账为正");
        int base=raw*(100+amp)/100;
        for(int extra:extras) if(extra) base=base*(100+extra)/100;
        CHECK_EQ(damage(1-side,DamageKind::NORMAL),base*(equal?2:1),"本次普通红伤独立乘2/门闭不乘");
        CHECK_EQ(ctx().ws.damage_add_pct[side],amp,"结算后不污染普通AMP账");
    }
    void cast(bool equal,int foe=-1) {pause(0,foe);finish(equal);}
};
void check_chain(int move,const std::vector<int>& ids,const std::vector<std::vector<int>>& args) {
    const auto rows=official_data::OfficialDataStore::instance().repository().load_skill_effects(move);
    CHECK_EQ(rows.size(),ids.size(),"真实链长");
    for(std::size_t i=0;i<ids.size();++i) {
        CHECK_EQ(rows[i].effect_id,ids[i],"真实效果链序");
        CHECK(rows[i].args==args[i],"零参1982不挪移后继切片");
    }
}
} // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());sbs_srand(510);
    check_chain(36588,{1982},{{}});
    check_chain(36928,{1982,1177,1225},{{},{},{3}});
    check_chain(38395,{1982,1133,1145},{{},{1,100},{1}});
    // A 零/正/负/混合/边界：双方各槽对应相等，不要求一方六槽彼此相等。
    const std::vector<Levels> equal_levels={{0,0,0,0,0,0},{1,1,1,1,1,1},
        {-1,-1,-1,-1,-1,-1},{-2,1,0,3,-1,2},{6,-6,5,-5,0,6}};
    for(int move:{36588,36928,38395}) for(int side:{0,1}) for(bool first:{true,false})
        for(const auto& lv:equal_levels) {
            Fight f(move,side,first);f.levels(lv,lv);f.cast(true);
            CHECK_EQ(f.ctx().skill_use_seq[side],1,"A 目标技能真实使用一次");
            if(move==38395) CHECK_EQ(f.damage(1-side,DamageKind::FIXED),600,"A 1133六槽匹配固伤不翻倍");
        }
    // B 每个槽单独异值都关门（尤其命中）；同符号不同档也不能以形态代替数值。
    for(int slot=0;slot<6;++slot) for(int side:{0,1}) for(bool first:{true,false})
        for(int delta:{-1,1}) {
            Levels a{},q{};q[slot]=delta;
            Fight f(kPure,side,first);f.levels(a,q);f.cast(false);
        }
    for(const auto& pair:std::vector<std::pair<Levels,Levels>>{
        {{1,1,1,1,1,1},{2,1,1,1,1,1}},
        {{-1,-1,-1,-1,-1,-1},{-1,-1,-1,-1,-1,-2}},
        {{1,2,-1,-2,0,0},{2,1,-2,-1,0,0}},
        {{0,0,0,0,0,0},{1,-1,0,0,0,0}}}) {
        Fight f;f.levels(pair.first,pair.second);f.cast(false);
    }
    // C 配对只改对手命中等级，不影响公式：raw相同，而红伤精确相差2倍。
    for(int side:{0,1}) {
        Fight a(kPure,side),q(kPure,side);
        q.levels({},{0,0,0,0,0,1});
        sbs_srand(510);a.cast(true);sbs_srand(510);q.cast(false);
        CHECK_EQ(a.ctx().ws.raw_attack_damage[side],q.ctx().ws.raw_attack_damage[side],"C 等级门不重写公式裸伤");
        CHECK_EQ(a.damage(1-side,DamageKind::NORMAL),q.damage(1-side,DamageKind::NORMAL)*2,"C 同种子攻击对照真倍率");
    }
    // D 对手真实20017高速移动（速+2）：采样是自己的命中链，不是选择期/回合初/回合末。
    for(int side:{0,1}) for(bool first:{true,false}) for(bool initially_equal:{true,false}) {
        Fight f(kPure,side,first);
        f.levels(initially_equal?Levels{}:Levels{0,0,0,0,2,0},{});
        const bool expected=first?initially_equal:!initially_equal;
        f.cast(expected,2);
        CHECK_EQ(f.ctx().ability_levels[1-side][4],2,"D 对手真实技能已提升速度2");
    }
    // E 同链后改等级不得重读：1177可把等值变异值、也可把异值变等值。
    for(int side:{0,1}) for(bool before_equal:{true,false}) {
        Fight f(36928,side);
        f.levels({0,0,0,0,0,1},{0,0,0,0,0,before_equal?1:2});f.cast(before_equal);
        CHECK_EQ(f.ctx().ability_levels[side][5],2,"E 后继1177真实强化翻倍");
        CHECK_EQ(f.ctx().ability_levels[1-side][5],before_equal?1:2,"E 对手等级不被1177改写");
        CHECK_EQ(f.damage(1-side,DamageKind::FIXED),0,"E 无下降时1225独立关门");
    }
    for(int side:{0,1}) {
        Fight f(38395,side);f.levels({0,0,0,0,0,5},{0,0,0,0,0,6});f.cast(false);
        CHECK_EQ(f.ctx().ability_levels[side][5],6,"E 1145令自身命中封顶6");
        CHECK_EQ(f.ctx().ability_levels[1-side][5],6,"E 后继令双方在伤害时已相同，不能回溯开1982");
        CHECK_EQ(f.damage(1-side,DamageKind::FIXED),500,"E 1133在1145之前只匹配五槽，粉伤不翻倍");
    }
    // F 显式的增伤组合夹具在真实桶前铺设：+50与独立2倍，四extra槽全占也不能丢1982。
    for(bool equal:{true,false}) for(int side:{0,1}) for(bool full:{true,false}) {
        Fight f(kPure,side);if(!equal) f.levels({},{0,0,0,0,0,1});f.pause();
        f.ctx().ws.damage_add_pct[side]=50;
        const std::array<int,4> extras=full?std::array<int,4>{10,20,30,40}:std::array<int,4>{};
        for(int i=0;i<4;++i)f.ctx().ws.damage_add_extra_mul[side][i]=extras[i];
        f.finish(equal,50,extras);
    }
    // 真实776纯载体18105前一轮建立窗口，而非仅人工注入百分比。
    for(int side:{0,1}) {
        Fight f(kPure,side);f.turn(3);f.pause();
        CHECK_EQ(f.ctx().ws.damage_add_pct[side],100,"F 真实776窗在下一回合写入通用AMP+100");
        f.finish(true,100);
        CHECK_EQ(f.damage(1-side,DamageKind::NORMAL),4*f.ctx().ws.raw_attack_damage[side],"F 通用2倍与1982独立2倍=4，不是3");
    }
    // G 本体/公式view隔离夹具：明确是桶前读面探针，不冒充三真实载体的改视图链。
    for(bool bodies_equal:{true,false}) {
        Fight f;
        if(!bodies_equal)f.levels({},{0,0,0,0,0,1});
        f.pause();
        f.ctx().ws.view_levels[1][5]=bodies_equal?1:0;
        f.finish(bodies_equal);
    }
    // H miss/盔/被控均无1982伤害；下一普通技能无误留。目标调用仍全部真实选技。
    for(int side:{0,1}) for(int kind:{0,1,2}) {
        Fight f(kPure,side);
        if(kind==0){f.b->pet(side).skills[0].must_hit=0;f.b->pet(side).skills[0].accuracy=0;}
        if(kind==1) REQUIRE(core_api().seal_skill(&f.ctx(),1-side,side,1982,false,true,1,0,false,-1,
                                EffectScope::ON_STAGE,false,100,false)>=0);
        if(kind==2) REQUIRE(apply_anomaly_raw(&f.ctx(),side,8,1,1-side)==ApplyAnomalyResult::SUCCESS);
        f.turn();
        CHECK_EQ(f.damage(1-side,DamageKind::NORMAL),0,"H 未命中/无效/被控无红伤");
        CHECK_EQ(f.ctx().ws.damage_add_pct[side],0,"H 不留通用增伤");
        CHECK_EQ(f.ctx().skill_use_seq[side],kind==2?0:1,"H 使用与执行语义分开");
        if(kind==2) (void)dispel_active_anomalies(&f.ctx(),side);
        f.turn(1);
        CHECK_EQ(f.damage(1-side,DamageKind::NORMAL),f.ctx().ws.raw_attack_damage[side],"H 下一普通攻击没有残留倍伤");
    }
    // I 阳性后普通技/NONE/第二次1982：不跨回合、重复使用不累计闭包增益。
    for(int side:{0,1}) {
        Fight f(kPure,side);const auto storage=f.ctx().plugin_storage.size();
        f.cast(true);f.turn(1);
        CHECK_EQ(f.damage(1-side,DamageKind::NORMAL),f.ctx().ws.raw_attack_damage[side],"I 阳性后普通攻击无残留");
        f.turn(-1);CHECK_EQ(f.damage(1-side,DamageKind::NORMAL),0,"I NONE不造成伤害");
        f.cast(true);
        CHECK_EQ(f.ctx().plugin_storage.size(),storage,"I 纯1982无storage驻留状态");
    }
    // J 同局双侧均带1982，各自本次倍率独立；对手普通攻击不被我方倍率污染。
    for(bool both:{true,false}) {
        Fight f;
        if(both) {
            auto p=carrier(kPure,10000),q=carrier(kPure,10);
            f.b=std::make_unique<ScenarioBattle>(make_party(p),make_party(q));f.b->start();
            f.ctx().event_center_.set_delivery_sink(&f.events);
        }
        f.turn(0,0);
        CHECK_EQ(f.damage(1,DamageKind::NORMAL),2*f.ctx().ws.raw_attack_damage[0],"J side0本次2倍");
        CHECK_EQ(f.damage(0,DamageKind::NORMAL),(both?2:1)*f.ctx().ws.raw_attack_damage[1],"J side1倍率仅来自自己的技能");
    }
    // K 正常防御仍落地：不可击穿最终归零不被倍伤复活，增伤也不是可抑制的挡伤检测。
    {
        Fight f;f.ctx().register_damage_effect(DamagePhase::FINAL_CORRECT,1,DamageEffectCategory::MITIGATE,
            [](BattleContext* c,int){c->resolvedDamage.final=0;});
        f.turn();CHECK(f.ctx().ws.raw_attack_damage[0]>0,"K 公式有伤害");
        CHECK_EQ(f.damage(1,DamageKind::NORMAL),0,"K 最终修正归零仍生效");
    }
    {
        Fight f;f.pause();f.b->pet(0).damage_suppress_mask=
            (1u<<static_cast<int>(DamageEffectCategory::BLOCK))|(1u<<static_cast<int>(DamageEffectCategory::DETECT));
        f.finish(true);
    }
    // L 全局分支接口不从SKILL_EFFECT后分叉；在此刻单独克隆真实FSM武装的红伤管线。
    // 副本夹具的命中等级不等，不自行武装；先结算副本再结算源，两边须各乘2。
    {
        Fight source, branch;
        branch.levels({},{0,0,0,0,0,1});
        source.pause();branch.pause();
        source.b->step();branch.b->step();
        CHECK(source.ctx().damage_pipeline_.clone_into(branch.ctx().damage_pipeline_),
              "L 1982已武装的红伤管线允许克隆");
        for(Fight* f:{&branch,&source}) {
            f->b->drive();
            const int raw=f->ctx().ws.raw_attack_damage[0];
            CHECK(raw>0,"L 克隆/源真实FSM都结算红伤");
            CHECK_EQ(f->damage(1,DamageKind::NORMAL),2*raw,"L 克隆/源各自消费1982且各乘2");
        }
    }
    // M 真实INPUT分支；只有首发36588带原生效果，其他技能都是无效果的10004。
    {
        const auto plain=make_pet(1,"K510-clone-control",{kHit,kHit,kHit,kHit,kHit},10,80,kHp);
        auto roster=make_party(plain);
        roster[0]=carrier(kPure,10000);
        for(int slot=1;slot<5;++slot) roster[0].skills[slot]=plain.skills[0];
        const auto& effects=roster[0].skills[0].effectBranches();
        const auto hit=effects.find(SkillExecResult::HIT);
        CHECK(hit!=effects.end() && hit->second.size()==1,"M 36588只带一个HIT效果");
        const auto& effect=hit->second.front().effect;
        CHECK(effect.id==1982 && effect.logic && !Skills::is_parsed_unit_effect(effect),"M 1982实际装配为原生效果");

        LocalBattleControl control;
        const auto root=control.start({SeerRobot(roster),SeerRobot(make_party(plain))},510,0,true);
        CHECK(root,root.error);
        const auto decision=[&](LocalBattleControl::Id id) -> const BattleContext& {
            const auto* ctx=control.context(id);
            CHECK(ctx && ctx->currentState==State::OPERATION_CHOOSE_SKILL_MEDICAMENT && ctx->need_input()
                  && !ctx->operation_collected[0] && !ctx->operation_collected[1],"M 稳定INPUT决策点");
            return *ctx;
        };
        const auto target_hp=[](const BattleContext& ctx){return ctx.seerRobot[1].elfPets[ctx.on_stage[1]].hp();};
        const int round=decision(root.id).roundCount;
        const int hp=target_hp(decision(root.id));
        const auto fork=control.clone(root.id);
        CHECK(fork,fork.error);
        CHECK_EQ(decision(fork.id).roundCount,round,"M 克隆从相同决策轮起步");
        const auto cast=control.submit(fork.id,0,BattleCloneAction::SelectSkill,0);
        CHECK(cast.primary.ok,cast.primary.error);
        const auto skip=control.submit(fork.id,1,BattleCloneAction::Skip);
        CHECK(skip.primary.ok,skip.primary.error);
        const auto& next=decision(fork.id);
        const int raw=next.ws.raw_attack_damage[0];
        CHECK(raw>0,"M 克隆真实执行36588");
        CHECK_EQ(target_hp(next),hp-2*raw,"M 克隆的1982正常倍伤");
        CHECK_EQ(target_hp(decision(root.id)),hp,"M 克隆结算不改变源对局");
        const auto after_use=control.clone(fork.id);
        CHECK(after_use,after_use.error);
    }
    std::cout<<"scenario_8990_k510_equal_levels_double PASS\n";return 0;
}
