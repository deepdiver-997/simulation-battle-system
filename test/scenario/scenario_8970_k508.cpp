// K508 / 8970：仅测SKILL_EFFECT(2222)，真实SQLite载体+真实BattleFsm，无直调被测函数。
// 数据 https://github.com/SeerAPI/seer-unity-assets （2026-11-24本区只读核验）。
// 37563纯链[150]；38148链[2359,1640,889,2222,964]切片[31,20]；
// 38623链[942,2222,815]切片[3,100,30]。38148的2359/1640缺实现，不宣称整技完备。
// HP当前值/上限不同面；断言满/差1、己方满/伤、双侧、先后手和真实回血前后变化。
// 〔源: resources/moves_lib/common.h:307-315〕
// 条件在本节点SKILL_EFFECT采样，随后仅红伤AMP吃增幅；不改威力/不把“提升150%”读成×1.5。
// 〔源: resources/moves_lib/j_cond_output2.cpp:63-78〕
// 〔源: src/fsm/battleContext.cpp:781-809〕
// 同链时序属同族建模口径，非官方实盘结论：942先吸取关门；815后附粉不回溯关门且不吃增幅。
// 〔源: resources/moves_lib/mortarion_skills.cpp:64-79〕
// 〔源: resources/moves_lib/j_order_pink.cpp:56-76〕
// 每腿停泊读威力视图/伤害快照，并测同通用区加法、红免/盔/miss/命中失效、0参数、
// 下一回合及换宠不残留。参数实验经Skills的正式覆盖/禁用面，不写共享DB或伪造效果号。

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <entities/pet_factory.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
constexpr int kHp = 12000;
constexpr int kPure = 37563;
constexpr int kHit = 10004;
constexpr int kHeal = 22685;
constexpr int kWindow = 26090;
constexpr int kUnchanged = -999;
Skills loaded(int move, int pct=kUnchanged, bool disabled=false) {
    if ((move!=kPure && move!=38148 && move!=38623) || (pct==kUnchanged && !disabled))
        return Skills(move);
    std::vector<EffectParamOverride> overrides;
    if (pct!=kUnchanged) overrides.push_back({move,2222,0,pct});
    DisabledEffects off;
    if (disabled) off.skill_effects={2222};
    // 这是手工数值测试载体，不宣称每只宠物实盘可学整套探针技。正式覆盖构造要求
    // 显式可学记录，故只在内存声明本测试载体可用本刀；技能全链仍从官方库加载。
    // 37563库有15801学习行，38623有4924隐藏行；38148库无可学映射，仍测其moves真链。
    official_data::MonsterRecord probe;
    probe.id=15801;
    probe.name="K508 explicit test carrier";
    probe.learnable_moves.push_back({move,1});
    return Skills(move,probe,overrides,off);
}
ElfPet pet(int move,int speed,int pct=kUnchanged,bool disabled=false) {
    auto p=make_pet(15801,"K508",{move,kHit,kHeal,kWindow,kHit},speed,200,kHp);
    p.skills[0]=loaded(move,pct,disabled);
    for (auto& s:p.skills) {
        s.must_hit=1;
        s.accuracy=100;
        s.critical_strike_rate=0;
    }
    return p;
}
struct Fight {
    std::unique_ptr<ScenarioBattle> b;
    int side;
    int move;
    Fight(int s=0,bool first=true,int m=kPure,int pct=kUnchanged,bool mirror=false,bool disabled=false)
        :side(s),move(m) {
        auto own=pet(m,first?300:100,pct,disabled);
        // 基值先制在on_selected内由独立节点物化，不能只改Skills::priority。
        // 38148为+3，用真实+3普通刀10630作速度对照；其余用0先制拍打。
        auto foe=pet(mirror?m:(m==38148?10630:kHit),first?100:300,pct,disabled);
        b=std::make_unique<ScenarioBattle>(make_party(s==0?own:foe),make_party(s==0?foe:own));
        b->start();
    }
    BattleContext& c() { return b->ctx(); }
    void at(State state) {
        for (int i=0;i<256 && b->state()!=state && b->state()!=State::FINISHED;++i) b->step();
        CHECK_EQ(b->state(),state,"有界FSM停泊命中目标时点");
    }
    void begin(int ownslot=0,int otherslot=0,unsigned seed=508) {
        c().seed_rng(seed);
        CHECK_EQ(c().rng().state(), SbsRng(seed).state(), "选择行动前设置对局随机种子");
        const int s0=side==0?ownslot:otherslot;
        const int s1=side==1?ownslot:otherslot;
        b->submit_operation(0,s0<0?Action::NONE:Action::SELECT_SKILL,std::max(0,s0));
        c().debug_step_mode=true;
        b->submit_operation(1,s1<0?Action::NONE:Action::SELECT_SKILL,std::max(0,s1));
        c().debug_step_mode=false;
    }
    void finish() {
        b->drive();
        CHECK_EQ(b->state(),State::OPERATION_CHOOSE_SKILL_MEDICAMENT,"完整一轮回到输入");
    }
};
struct Shot {
    int target_before=0,target_after_effect=0,target_after_red=0,owner_before=0;
    int power=0,pct=0,raw=0,final=0,add=0,hit_count=0;
    bool rewritten=false,is_red=false;
    SkillExecResult result=SkillExecResult::SKILL_INVALID;
};
Shot shot(Fight& f,bool first,int ownslot=0,int otherslot=0,unsigned seed=508) {
    f.begin(ownslot,otherslot,seed);
    const State effect=first?State::BATTLE_FIRST_SKILL_EFFECT:State::BATTLE_SECOND_SKILL_EFFECT;
    const State damage=first?State::BATTLE_FIRST_ATTACK_DAMAGE:State::BATTLE_SECOND_ATTACK_DAMAGE;
    f.at(effect);
    CHECK_EQ(f.c().preemptive_right,f.side==(first?0:1)?PreemptiveRight::SEER_ROBOT_1:
             PreemptiveRight::SEER_ROBOT_2,"实际先后手归属，不只看速度");
    Shot out;
    out.target_before=f.c().getPet(1-f.side).hp();
    out.owner_before=f.c().getPet(f.side).hp();
    f.b->step();
    CHECK_EQ(f.b->state(),damage,"技能效果在红伤阶段之前");
    out.target_after_effect=f.c().getPet(1-f.side).hp();
    out.power=f.c().ws.skill_power_view[f.side].value;
    out.rewritten=f.c().ws.skill_power_view[f.side].rewritten;
    out.pct=static_cast<int>(f.c().ws.damage_add_pct[f.side]);
    out.result=f.c().ws.skill_exec_result[f.side];
    f.b->step();
    out.target_after_red=f.c().getPet(1-f.side).hp();
    out.raw=f.c().ws.raw_attack_damage[f.side];
    out.final=f.c().resolvedDamage.final;
    out.add=f.c().resolvedDamage.addPct;
    out.is_red=f.c().resolvedDamage.isRed;
    out.hit_count=f.c().resolvedDamage.hitCount;
    return out;
}
void red(const Shot& s,int pct,int power,const std::string& label) {
    CHECK_EQ(s.result,SkillExecResult::HIT,label+"真实命中分支");
    CHECK_EQ(s.power,power,label+"基础威力未改写");
    CHECK(!s.rewritten,label+"未触发变威力重算");
    CHECK_EQ(s.pct,pct,label+"通用增伤槽正确");
    CHECK_EQ(s.add,pct,label+"AMP快照百分点正确");
    CHECK(s.is_red && s.raw>0,label+"真实红伤非空");
    CHECK_EQ(s.final,static_cast<int>(static_cast<long long>(s.raw)*(100+pct)/100),
             label+"AMP逐整数公式，提升150%是乘2.5");
    CHECK_EQ(s.target_after_effect-s.target_after_red,s.final,label+"红伤真实落血");
}
int pct_of(int move) { return move==kPure?150:(move==38148?20:100); }
int power_of(int move) { return move==kPure?70:(move==38148?90:160); }
void turn(Fight& f,int ownslot,int otherslot=-1) {
    const int before=f.c().roundCount;
    f.begin(ownslot,otherslot);
    f.finish();
    CHECK_EQ(f.c().roundCount,before+1,"完整一轮推进恰1");
}
}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    // A 全部真实链与切片，验证0参兄弟不吞2222参数。friend链也必须为空。
    const std::vector<std::pair<int,std::vector<std::pair<int,std::vector<int>>>>> chains={
        {37563,{{2222,{150}}}},
        {38148,{{2359,{}},{1640,{}},{889,{31}},{2222,{20}},{964,{}}}},
        {38623,{{942,{3}},{2222,{100}},{815,{30}}}}
    };
    const auto& repo=official_data::OfficialDataStore::instance().repository();
    for (const auto& [move,want]:chains) {
        const auto got=repo.load_skill_effects(move);
        CHECK_EQ(got.size(),want.size(),"A 载体全链长度");
        for (std::size_t i=0;i<want.size();++i) {
            CHECK_EQ(got[i].effect_id,want[i].first,"A 载体效果次序");
            CHECK(got[i].args==want[i].second,"A 参数正式切片");
        }
    }
    // B 全载体×双侧×先后手×对手满/差1×自身满/伤。对照局正式禁用2222，其他同种子同条件。
    for (int move:{kPure,38148,38623}) for (int side:{0,1}) for (bool first:{true,false})
        for (int missing:{0,1}) for (int own_missing:{0,37}) {
        Fight live(side,first,move),control(side,first,move,kUnchanged,false,true);
        live.c().getPet(1-side).hp()=control.c().getPet(1-side).hp()=kHp-missing;
        live.c().getPet(side).hp()=control.c().getPet(side).hp()=kHp-own_missing;
        const auto a=shot(live,first),z=shot(control,first);
        const int pct=missing==0?pct_of(move):0;
        red(a,pct,power_of(move),"B live");
        red(z,0,power_of(move),"B disabled");
        CHECK_EQ(a.target_before,kHp-missing,"B 门读对手当前HP");
        CHECK_EQ(a.raw,z.raw,"B 同种子裸伤一致，未偷偷改威力/多耗随机");
        CHECK_EQ(a.target_before-a.target_after_effect,z.target_before-z.target_after_effect,
                 "B 2222不增幅链内942/815的粉伤");
        if (move==38623 && !first)
            CHECK_EQ(a.target_before-a.target_after_effect,a.owner_before*30/100,"B 815后手附粉独立");
        if (!first) CHECK(a.owner_before<kHp,"B 确实经历对手先手攻击，自身非满仍不阻挡2222");
        live.finish(); control.finish();
    }
    // C 上限读面不能错读当前HP，也不能使用己方上限：双方上限不相等、当前HP偶然相等。
    for (int side:{0,1}) {
        Fight f(side);
        f.c().getPet(side).numericalBase[NumericalPropertyIndex::HP]=kHp/2;
        f.c().getPet(side).hp()=kHp/2;
        f.c().getPet(1-side).hp()=kHp/2;
        const auto a=shot(f,true);
        red(a,0,70,"C 对手半血但与己方等血");
        f.finish();
    }
    // D 双方镜像：后手自身已受伤，但其目标（先手方）仍满，双方各+150%，互不污染。
    for (int side:{0,1}) {
        Fight f(side,true,kPure,kUnchanged,true);
        auto a=shot(f,true);
        red(a,150,70,"D 镜像先手");
        f.at(State::BATTLE_SECOND_SKILL_EFFECT);
        CHECK(f.c().getPet(1-side).hp()<kHp,"D 后手自身已伤");
        CHECK_EQ(f.c().getPet(side).hp(),kHp,"D 后手目标仍满");
        f.b->step();
        CHECK_EQ(f.c().ws.damage_add_pct[1-side],150,"D 后手只加自己槽");
        f.b->step();
        CHECK_EQ(f.c().resolvedDamage.addPct,150,"D 后手AMP仅消费后手侧");
        CHECK_EQ(f.c().resolvedDamage.final,f.c().ws.raw_attack_damage[1-side]*250/100,
                 "D 镜像后手也实际增幅");
        f.finish();
    }
    // E 真实对手回血动作在先：选技时目标差1，技能执行时已回满，应触发，而非选择期缓存。
    for (int side:{0,1}) {
        Fight f(side,false);
        f.c().getPet(1-side).hp()=kHp-1;
        auto a=shot(f,false,0,2);
        CHECK_EQ(a.target_before,kHp,"E 对手真实回血技已钳满");
        red(a,150,70,"E 先回满后命中");
        f.finish();
    }
    // F 38623链首942：目标带可消回合窗时先吸1/3，2222看到已伤，不能用链首/选技时快照。
    for (int side:{0,1}) {
        Fight f(side,true,38623),control(side,true,38623,kUnchanged,false,true);
        for (Fight* p:{&f,&control}) {
            // 对手真实属性技先挂“下回合翻倍”窗口；当前回合无攻击，仍满体。
            turn(*p,-1,3);
            CHECK(p->c().has_round_effects(1-side),"F 真实776回合窗已挂");
            CHECK_EQ(p->c().getPet(1-side).hp(),kHp,"F 942执行前目标仍满");
        }
        auto a=shot(f,true),z=shot(control,true);
        CHECK_EQ(a.target_before,kHp,"F 进入本链时目标满");
        CHECK_EQ(a.target_after_effect,kHp-kHp/3,"F 942先吸取1/3");
        red(a,0,160,"F 链首吸取关满体门");
        CHECK_EQ(a.final,z.final,"F 2222禁用与门闭相同，粉伤不被扩大");
        CHECK(!f.c().has_round_effects(1-side),"F 942真实消窗成功");
        f.finish(); control.finish();
    }
    // G 同通用增伤区加法，而非覆盖/另乘：真实776窗口+100与2222+150合为+250。
    for (int side:{0,1}) {
        Fight f(side);
        turn(f,3);
        CHECK(f.c().has_round_effects(side),"G 真实776窗口在位");
        const auto a=shot(f,true);
        red(a,250,70,"G 通用增伤加算");
        f.finish();
    }
    // H 正式参数覆盖0/负/非官方37档：在位即消费，不把0改回默认150，不写死载体量。
    for (int pct:{0,-1,37}) {
        Fight f(0,true,kPure,pct);
        const auto a=shot(f,true);
        red(a,std::max(0,pct),70,"H 参数覆盖");
        f.finish();
    }
    // I miss / 技能无效 / 仅命中效果失效 / 白板：不能因为目标满体绕过正常失效通道。
    for (int side:{0,1}) for (int mode:{0,1,2,3}) {
        Fight f(side);
        auto& c=f.c();
        if (mode==0) { c.getPet(side).skills[0].must_hit=0; c.getPet(side).skills[0].accuracy=0; }
        if (mode==1) c.rule_center_.grant_seal(1-side,c.on_stage[1-side],2222,side,
            SealKind::SEAL_ATTACK,1,0,false);
        if (mode>=2) c.rule_center_.grant_hit_invalid(1-side,c.on_stage[1-side],2222,
            mode==2?static_cast<int>(HitInvalidMode::kEffectsOnly):static_cast<int>(HitInvalidMode::kFullNull),
            1,false);
        const auto a=shot(f,true);
        CHECK_EQ(a.pct,0,"I 无效路径不注册2222");
        CHECK(!a.rewritten,"I 不能靠变威力打穿失效");
        if (mode<=1) {
            CHECK_EQ(a.result,SkillExecResult::SKILL_INVALID,"I miss/盔为技能无效");
            CHECK_EQ(a.target_before,a.target_after_red,"I miss/盔不造成红伤");
        } else {
            // ③层是HIT结果+逐节点nullify过滤，不把技能整体改成SKILL_INVALID。
            CHECK_EQ(a.result,SkillExecResult::HIT,"I ③层保留技能命中分支");
            CHECK(f.c().ws.hit_invalid_detected[side],"I ③层命中失效确实被消费");
            if (mode==2) { CHECK(a.raw>0,"I 保留真实红伤"); CHECK_EQ(a.final,a.raw,"I 红伤保留但不增幅"); }
            else CHECK_EQ(a.final,0,"I 白板最终红伤归0");
        }
        f.finish();
    }
    // J 红伤免疫：门仍采样+150，但不能绕过BLOCK；满体目标真实保持满体。
    for (int side:{0,1}) {
        Fight f(side);
        f.c().grant_immunity(1-side,ImmunityType::DAMAGE,coverage_all(),0,2,0,false,
                             EffectScope::ON_STAGE,1,2222);
        const auto a=shot(f,true);
        CHECK_EQ(a.pct,150,"J 2222本节点正常执行");
        CHECK(a.raw>0,"J 非空红伤进入管线");
        CHECK_EQ(a.final,0,"J 红免在AMP后正常归零");
        CHECK_EQ(a.target_after_red,kHp,"J 无穿红免掉血");
        f.finish();
    }
    // K 下一回合重判、普通技能与换宠无残留；回血通过正式原语，不动最大HP。
    for (int side:{0,1}) {
        Fight f(side);
        auto a=shot(f,true); red(a,150,70,"K R1满体"); f.finish();
        auto b=shot(f,true); red(b,0,70,"K R2已伤重判");
        CHECK_EQ(b.pct,0,"K 实际下轮ROUND_START后reset清增幅"); f.finish();
        REQUIRE(heal_amount(&f.c(),1-side,kHp)==HealResult::SUCCESS);
        CHECK_EQ(f.c().getPet(1-side).hp(),kHp,"K 原语恢复目标满体");
        auto d=shot(f,true); red(d,150,70,"K R3回满再开"); f.finish();
        auto e=shot(f,true,1); red(e,0,40,"K R4普通刀不继承"); f.finish();
        f.b->submit_operation(side,Action::CHOOSE_PET,1);
        f.b->submit_operation(1-side,Action::NONE,0);
        f.finish();
        CHECK_EQ(f.c().on_stage[side],1,"K 换宠真实落地");
        auto g=shot(f,true,1); red(g,0,40,"K 换宠后普通刀无残留"); f.finish();
    }
    std::cout << "scenario_8970 K508 PASS: 2222 three carriers / HP sampling / red AMP / invalid paths\n";
    return 0;
}
