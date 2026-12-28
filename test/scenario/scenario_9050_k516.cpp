// K516 / 9050：510 的单一真实 BattleFsm 回归；未调用被测函数、未写 DB。
// 来源 https://github.com/SeerAPI/seer-unity-assets ，2026-11-24 本区只读双表核验：
// 14650/17007 全部两个载体均 [510]/[200]，一参、iconHit；无覆盖/程序/选择路由。
// 物防门取引擎本体槽2，特防槽3与官方槽码1不能混用。
// 〔源: include/fsm/battleContext.h:409-413〕
// 〔源: resources/moves_lib/k475_anomaly_cond_stat_change.cpp:33-38〕
// HIT/失效路由、封回复/修正/恢复事件采用现有内核契约；不是官方对局实测。
// 〔源: src/entities/skills.cpp:193-195〕〔源: src/entities/skills.cpp:1255-1263〕
// 〔源: src/primitives/battle_primitives.cpp:1486-1495〕
// 〔源: src/primitives/battle_primitives.cpp:1513-1532〕
// 对照：两纯载体×双方×先后；六槽/零负/本方正级；本体与视图、面板分离；
// 固定量/显式零负参数/禁用；钳满/封/修正；miss/盔/两类命中失效；双侧与跨回合。
// 同链时序探针仅调用正式 stat_change 设置受控门，不伪造官方组合技能或伤害事件。
#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <vector>
#include <entities/pet_factory.h>
#include <plugin/core_api.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"
using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
constexpr int kHp = 8000, kPlain = 10004, kDef = 2, kSpDef = 3;

Skills loaded(int move, int amount, bool disabled) {
    if (amount == 200 && !disabled) return Skills(move);
    official_data::MonsterRecord probe;
    probe.id = 51001; probe.name = "K516 explicit parameter fixture";
    probe.learnable_moves.push_back({move, 1});
    DisabledEffects off;
    std::vector<EffectParamOverride> overrides;
    if (disabled) off.skill_effects = {510};
    else overrides.push_back({move, 510, 0, amount});
    return Skills(move, probe, overrides, off);
}
ElfPet carrier(int move, int speed, int amount, bool disabled, int maxhp) {
    auto p = make_pet(51001, "K516", {move, kPlain, kPlain, kPlain, kPlain},
                      speed, 150, maxhp);
    if (move == 14650 || move == 17007) p.skills[0] = loaded(move, amount, disabled);
    for (auto& skill : p.skills) { skill.must_hit = true; skill.critical_strike_rate = 0; }
    return p;
}
struct Fight {
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    int side; bool first;
    std::size_t storage_slots;
    Fight(int s=0, bool f=true, int move=14650, int amount=200,
          bool disabled=false, int maxhp=kHp, int foe_move=kPlain) : side(s), first(f) {
        auto own = carrier(move, f ? 10000 : 100, amount, disabled, maxhp);
        auto foe = carrier(foe_move, f ? 100 : 10000, 200, false, kHp);
        b = std::make_unique<ScenarioBattle>(make_party(s == 0 ? own : foe),
                                            make_party(s == 0 ? foe : own));
        b->start(); c().event_center_.set_delivery_sink(&events);
        p(side).hp() = maxhp / 2;
        p(1-side).hp() = kHp * 3 / 4;
        storage_slots = c().plugin_storage.size();
    }
    BattleContext& c() { return b->ctx(); }
    ElfPet& p(int s) { return b->pet(s); }
    State effect_state() const {
        return first ? State::BATTLE_FIRST_SKILL_EFFECT : State::BATTLE_SECOND_SKILL_EFFECT;
    }
    void level(int target, int slot, int value) {
        (void)stat_change(&c(), target, slot, value - c().ability_levels[target][slot]);
        CHECK_EQ(c().ability_levels[target][slot], value, "正式等级原语铺设本体");
    }
    void at(State state) {
        for (int i=0; i<256 && b->state()!=state && b->state()!=State::FINISHED; ++i) b->step();
        CHECK_EQ(b->state(), state, "有界真实FSM停在目标时点");
    }
    void begin(int own=0, int foe=-2) {
        if (foe == -2) foe = first ? -1 : 0;
        events.clear(); c().seed_rng(516);
        CHECK_EQ(c().rng().state(), 516u, "选择行动前设置对局随机种子");
        const int a = side == 0 ? own : foe, d = side == 1 ? own : foe;
        b->submit_operation(0, a < 0 ? Action::NONE : Action::SELECT_SKILL, std::max(0, a));
        c().debug_step_mode = true;
        b->submit_operation(1, d < 0 ? Action::NONE : Action::SELECT_SKILL, std::max(0, d));
        c().debug_step_mode = false;
    }
    void finish() {
        b->drive();
        CHECK_EQ(b->state(), State::OPERATION_CHOOSE_SKILL_MEDICAMENT, "本轮完整收尾等待输入");
        CHECK_EQ(c().plugin_storage.size(), storage_slots, "瞬时效果未增加持久storage");
        for (const auto& item : c().event_center_.watchers())
            CHECK(item.second.source_effect_id != 510, "无510监听残留");
    }
};
int heal_sum(const Fight& f, int target) {
    int sum = 0;
    for (const auto& e : f.events)
        if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == target) sum += e.amount;
    return sum;
}
struct Shot {
    int before, after_effect, after_attack, foe_before, foe_after_effect, foe_after_attack;
    SkillExecResult result;
};
Shot execute_at_effect(Fight& f) {
    CHECK_EQ(f.b->state(), f.effect_state(), "不直调效果，由FSM执行节点");
    const int first_side = f.first ? f.side : 1-f.side;
    CHECK_EQ(f.c().preemptive_right, first_side == 0 ? PreemptiveRight::SEER_ROBOT_1
                                                    : PreemptiveRight::SEER_ROBOT_2,
             "实际先后手符合受控速度");
    Shot s{}; s.before=f.p(f.side).hp(); s.foe_before=f.p(1-f.side).hp();
    f.b->step();
    s.after_effect=f.p(f.side).hp(); s.foe_after_effect=f.p(1-f.side).hp();
    s.result=f.c().ws.skill_exec_result[f.side];
    f.b->step();
    s.after_attack=f.p(f.side).hp(); s.foe_after_attack=f.p(1-f.side).hp();
    return s;
}
Shot strike(Fight& f, int own=0, int foe=-2) {
    f.begin(own, foe); f.at(f.effect_state()); return execute_at_effect(f);
}
void expected(Fight& f, const Shot& s, int want) {
    CHECK_EQ(s.after_effect-s.before, want, "固定恢复在SKILL_EFFECT即时落地");
    CHECK_EQ(s.after_attack, s.after_effect, "伤害阶段不重复恢复或延迟恢复");
    CHECK_EQ(s.foe_after_effect, s.foe_before, "恢复归自身，不给对手治疗或扣血");
    CHECK_EQ(heal_sum(f, f.side), want, "正式恢复事件与HP实际收益一致");
    int count=0;
    for (const auto& e : f.events) if (e.type==EventType::EVENT_HEAL_RESTORED && e.target==f.side) {
        ++count; CHECK_EQ(e.state, static_cast<int>(f.effect_state()), "恢复事件时点合法");
    }
    CHECK_EQ(count, want > 0 ? 1 : 0, "每次只恢复一次，归零不发伪事件");
    CHECK_EQ(f.c().ws.last_heal_amount[f.side], want, "正式恢复台账非裸写HP");
}
void positive(int side=0, bool first=true, int move=14650) {
    Fight f(side, first, move); f.level(1-side, kDef, 1);
    const auto s=strike(f); expected(f, s, 200);
    CHECK_EQ(s.result, SkillExecResult::HIT, "真实命中正腿");
    CHECK(s.foe_after_attack < s.foe_after_effect, "真实攻击伤害仍然发生");
    f.finish();
}

void carriers_and_slots() {
    for (int move : {14650,17007}) {
        Skills skill(move);
        CHECK_EQ(skill.rawEffectRecords().size(), 1u, "真实载体只有一条效果");
        const auto& rec=skill.rawEffectRecords().front();
        CHECK_EQ(rec.effect_id, 510, "加载真510，不拼假ID");
        CHECK_EQ(rec.args.size(), 1u, "双表切片一参");
        CHECK_EQ(rec.args[0], 200, "两个纯载体都加载固定200");
        for (int side : {0,1}) for (bool first : {true,false}) positive(side, first, move);
    }
    for (int side : {0,1}) {
        for (int slot=0; slot<6; ++slot) {
            Fight f(side); f.level(1-side, slot, 2);
            auto s=strike(f); expected(f,s,slot==kDef ? 200 : 0); f.finish();
        }
        for (int level : {-6,-1,0,1,6}) {
            Fight f(side,true,17007); f.level(1-side,kDef,level);
            auto s=strike(f); expected(f,s,level>0 ? 200 : 0); f.finish();
        }
        Fight own(side); own.level(side,kDef,6);
        auto s=strike(own); expected(own,s,0); own.finish();
        Fight mixed(side); mixed.level(1-side,kDef,-1); mixed.level(1-side,kSpDef,6);
        s=strike(mixed); expected(mixed,s,0); mixed.finish();
    }
}
void body_not_view_or_value() {
    // 故意在效果节点前分离公式视图与真实等级；不是修改生产状态模型。
    for (int body : {0,2}) for (int view : {-6,6}) {
        Fight f; f.level(1,kDef,body); f.begin(); f.at(f.effect_state());
        f.c().ws.view_levels[1][kDef]=view;
        auto s=execute_at_effect(f); expected(f,s,body>0 ? 200 : 0);
        CHECK_EQ(f.c().ability_levels[1][kDef],body,"510不改等级本体"); f.finish();
    }
    for (int base : {1,1000}) {
        Fight f; f.p(1).numericalBase[NumericalPropertyIndex::DEFENSE]=base;
        auto s=strike(f); expected(f,s,0); f.finish();
    }
}
void parameters_and_heal_channel() {
    for (int maxhp : {3000,9000}) for (int amount : {-1,0,37,200,401}) {
        Fight f(0,true,17007,amount,false,maxhp); f.level(1,kDef,6);
        auto s=strike(f); expected(f,s,std::max(0,amount)); f.finish();
    }
    Fight disabled(1,false,14650,200,true); disabled.level(0,kDef,1);
    auto s=strike(disabled); expected(disabled,s,0); disabled.finish();
    for (int mod : {-150,-100,-50,-1,0,25,50}) {
        Fight f(1,false,17007,201); f.level(0,kDef,1); f.c().heal_mod_pct[1]=mod;
        auto shot=strike(f); expected(f,shot,std::max(0,201*(100+mod)/100)); f.finish();
    }
    for (int missing : {0,1,150,200,201}) {
        Fight f; f.level(1,kDef,1); f.p(0).hp()=kHp-missing;
        auto shot=strike(f); expected(f,shot,std::min(200,missing)); f.finish();
    }
    for (int side : {0,1}) for (bool first : {true,false}) {
        Fight f(side,first); f.level(1-side,kDef,1);
        f.c().grant_immunity(side,ImmunityType::HEAL_BLOCK,coverage_all(),0,2,0,false,
                             EffectScope::ON_STAGE,0,510);
        auto shot=strike(f); expected(f,shot,0);
        CHECK(shot.foe_after_attack<shot.foe_after_effect,"封回复不封攻击伤害"); f.finish();
    }
}
void invalid_and_miss() {
    for (int move : {14650,17007}) for (int side : {0,1})
        for (bool first : {true,false}) for (int mode : {0,1,2,3}) {
        Fight f(side,first,move); f.level(1-side,kDef,1);
        if (mode==0) { f.p(side).skills[0].must_hit=false; f.p(side).skills[0].accuracy=0; }
        if (mode==1) f.c().rule_center_.grant_seal(1-side,f.c().on_stage[1-side],510,side,
                                                SealKind::SEAL_ATTACK,1,0,false);
        if (mode>=2) f.c().rule_center_.grant_hit_invalid(1-side,f.c().on_stage[1-side],510,
            mode==2 ? static_cast<int>(HitInvalidMode::kEffectsOnly)
                    : static_cast<int>(HitInvalidMode::kFullNull),1,false);
        auto s=strike(f); expected(f,s,0);
        if (mode<=1) CHECK_EQ(s.result,SkillExecResult::SKILL_INVALID,"miss/盔真实无效分支");
        else {
            CHECK_EQ(s.result,SkillExecResult::HIT,"命中效果失效仍标记命中");
            CHECK(f.c().ws.hit_invalid_detected[side],"命中失效票实际消费");
        }
        if (mode==2) CHECK(s.foe_after_attack<s.foe_after_effect,"仅效果无效仍有红伤");
        else CHECK_EQ(s.foe_after_attack,s.foe_after_effect,"miss/盔/白板无红伤");
        f.finish();
    }
}
void no_residue_and_both_sides() {
    for (int side : {0,1}) {
        Fight f(side); f.level(1-side,kDef,1);
        auto s=strike(f); expected(f,s,200); f.finish();
        // 条件仍真，下一回合普通无效果技能不得继承回复。
        s=strike(f,1); expected(f,s,0); f.finish();
        f.level(1-side,kDef,0);
        s=strike(f); expected(f,s,0); f.finish();
        f.level(1-side,kDef,1);
        s=strike(f); expected(f,s,200); f.finish();
    }
    for (int side : {0,1}) for (int move : {14650,17007}) {
        Fight f(side,true,move,200,false,kHp,move==14650 ? 17007 : 14650);
        f.level(0,kDef,1); f.level(1,kDef,1); f.begin(0,0);
        f.at(State::BATTLE_FIRST_SKILL_EFFECT);
        auto first=execute_at_effect(f); expected(f,first,200);
        f.side=1-side; f.first=false; f.at(State::BATTLE_SECOND_SKILL_EFFECT);
        auto second=execute_at_effect(f); expected(f,second,200);
        CHECK_EQ(heal_sum(f,side),200,"先手恢复归先手本人");
        CHECK_EQ(heal_sum(f,1-side),200,"后手恢复归后手本人"); f.finish();
    }
}
// 唯一测试探针：同链前/后改变对手物防，走正式原语，不调用510本体。
EffectResult set_defense_probe(BattleContext* ctx,const EffectArgs& a) {
    (void)stat_change(ctx,a.int_args[1],kDef,a.int_args[2]-ctx->ability_levels[a.int_args[1]][kDef]);
    return EffectResult::kOk;
}
void node_timing() {
    for (bool before : {true,false}) for (int initial : {0,1}) {
        Fight f; f.level(1,kDef,initial);
        // 白盒注入改走 with_forked_body（P1 后体为共享不可变体；写时复制 = 旧逐实例语义）。
        f.p(0).skills[0].with_forked_body([&](SharedSkillBody& body){
            auto& chain=body.effectBranches[SkillExecResult::HIT];
            // 使用既有4号标注受控等级探针；不新增任何注册点或伪官方载体。
            SkillEffectNode probe(Effect(4,0,0,0,EffectArgs(std::vector<int>{0,1,1-initial}),
                                         &set_defense_probe),State::BATTLE_FIRST_SKILL_EFFECT);
            if (before) chain.insert(chain.begin(),probe); else chain.push_back(probe);
        });
        auto s=strike(f); expected(f,s,(before ? 1-initial : initial)>0 ? 200 : 0);
        CHECK_EQ(f.c().ability_levels[1][kDef],1-initial,"时序探针确实改变物防门");
        f.finish();
    }
}
} // namespace
int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    carriers_and_slots();
    body_not_view_or_value();
    parameters_and_heal_channel();
    invalid_and_miss();
    no_residue_and_both_sides();
    node_timing();
    std::cout << "scenario_9050 K516 PASS\n";
    return 0;
}
