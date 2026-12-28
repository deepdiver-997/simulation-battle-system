// K507 / 8960：1506 非龙系对手门固定回血，真实四载体 + BattleFsm。
// 数据依据 https://github.com/SeerAPI/seer-unity-assets （2026-11-24 本区只读SQLite重核）。
// 三纯载体28356/33718/37144，35310混链1506+1131；量由真实切片或词条编辑通道输入。
// 龙系兼容口径沿K485：双方属性槽可容纳单/复合type_id，在场读临时视图。
// 〔源: resources/moves_lib/k485_carry_2417_dragon_gate.cpp:138-139〕
// 〔源: resources/moves_lib/k485_carry_2417_dragon_gate.cpp:205-208〕
// 本场景以运行时componentsOf作为独立类型判据，并以真实工厂和56复制属性验证读面；
// 尚无1506专属官方改系实测，以下锁定项目兼容口径，不宣称新增官方裁决。
// 〔源: src/entities/pet_factory.cpp:334-337〕
// 〔源: resources/moves_lib/j_element_copy.cpp:50-54〕
// 恢复事件锁目标、实际量与emit时点；正常heal_amount受封疗/修正/满血截断。
// 〔源: src/primitives/battle_primitives.cpp:1490-1495〕
// 〔源: src/primitives/battle_primitives.cpp:1521-1532〕
// 混链只验证1131原行为及顺序，不改它；所有被测1506均由真实选技驱动，不直调函数。
// 〔源: resources/moves_lib/chaos_sorensen_skills.cpp:121-145〕

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <optional>
#include <vector>
#include <entities/elemental-attributes.h>
#include <entities/pet_factory.h>
#include <plugin/core_api.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
constexpr int kHp = 4000;
constexpr int kStartHp = 600;
constexpr int kAttr = 28356;
constexpr int kHit = 10004;
constexpr int kCopy = 20145;
int learner(int move) {
    switch (move) {
        case 28356: return 4523;
        case 33718: return 3946;
        case 35310: return 4262;
        case 37144: return 4607;
        default: std::abort();
    }
}
ElfPet carrier(int move, int speed, std::optional<int> amount = {}) {
    auto p = make_pet(learner(move), "K507-1506", {move,kHit,kCopy,kHit,kHit}, speed,80,kHp);
    const auto m = official_data::OfficialDataStore::instance().repository().load_monster(learner(move));
    REQUIRE(m.has_value());
    // 真可学性检查；只有指定边界用词条覆盖，不手改注册节点或替换效果函数。
    std::vector<EffectParamOverride> overrides;
    if (amount) overrides.push_back({move,1506,0,*amount});
    p.skills[0] = Skills(move,*m,overrides);
    for (auto& s : p.skills) { s.must_hit=1; s.critical_strike_rate=0; }
    p.elementalAttributes = {1,0};
    return p;
}
struct Fight {
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    int side;
    bool first;
    Fight(int move=kAttr, int owner=0, bool own_first=true,
          std::array<int,2> foe_types={8,0}, std::array<int,2> own_types={1,0},
          std::optional<int> amount={}) : side(owner), first(own_first) {
        auto p=carrier(move,first?300:100,amount);
        auto q=make_pet(1,"K507-control",{kHit,kHit,kCopy,kHit,kHit},first?100:300,80,kHp);
        for (auto& s:q.skills) { s.must_hit=1; s.critical_strike_rate=0; }
        p.elementalAttributes=own_types;
        q.elementalAttributes=foe_types;
        b=std::make_unique<ScenarioBattle>(make_party(side==0?p:q),make_party(side==0?q:p));
        b->start();
        b->pet(side).hp()=kStartHp;
        b->pet(1-side).hp()=3000;
        b->ctx().event_center_.set_delivery_sink(&events);
    }
    BattleContext& ctx() { return b->ctx(); }
    void clear_events() {
        ctx().event_center_.drain(&ctx(),ctx().roundCount,ctx().watcher_valid_id);
        events.clear();
    }
    void turn(int own_slot=0,int foe_slot=-1) {
        clear_events();
        const int r=ctx().roundCount;
        b->submit_operation(side,own_slot<0?Action::NONE:Action::SELECT_SKILL,std::max(0,own_slot));
        b->submit_operation(1-side,foe_slot<0?Action::NONE:Action::SELECT_SKILL,std::max(0,foe_slot));
        b->drive();
        CHECK_EQ(ctx().roundCount,r+1,"有界完成真实FSM一轮");
    }
    int damage_to(int target) const {
        int n=0;
        for (const auto& e:events)
            if (e.type==EventType::EVENT_TAKE_DAMAGE && e.target==target) n+=e.amount;
        return n;
    }
    int healing(int target) const {
        int n=0;
        for (const auto& e:events)
            if (e.type==EventType::EVENT_HEAL_RESTORED && e.target==target) n+=e.amount;
        return n;
    }
    void check_heal(int amount, const std::string& tag, int initial=kStartHp) {
        int count=0;
        for (const auto& e:events) if (e.type==EventType::EVENT_HEAL_RESTORED) {
            ++count;
            CHECK_EQ(e.target,side,tag+" 恢复事件只给自身");
            CHECK_EQ(e.amount,amount,tag+" 恢复实得量，不是名义量");
            CHECK_EQ(e.state,static_cast<int>(first?State::BATTLE_FIRST_SKILL_EFFECT:
                State::BATTLE_SECOND_SKILL_EFFECT),tag+" emit位于本侧SKILL_EFFECT");
        }
        CHECK_EQ(count,amount>0?1:0,tag+" 单次恢复；零实得不伪发事件");
        CHECK_EQ(b->pet(side).hp(),initial+amount-damage_to(side),tag+" HP精确守恒");
    }
};
std::vector<int> dragon_ids() {
    std::vector<int> out;
    for (const auto& [id,parts]:ElementalAttributes::typeComponents)
        if (parts.first==15 || parts.second==15) out.push_back(id);
    std::sort(out.begin(),out.end());
    return out;
}
void paused_cast(Fight& f) {
    f.clear_events();
    f.ctx().debug_step_mode=true;
    f.b->submit_operation(f.side,Action::SELECT_SKILL,0);
    f.b->submit_operation(1-f.side,Action::NONE,0);
    f.ctx().debug_step_mode=false;
    for (int i=0;i<160 && f.b->state()!=State::BATTLE_FIRST_SKILL_EFFECT;++i) f.b->step();
    CHECK_EQ(f.b->state(),State::BATTLE_FIRST_SKILL_EFFECT,"停泊到真实技能效果桶前");
}
} // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    sbs_srand(507);
    // A 四真实载体、精确全链/参数，双方且先/后手；对手实际出普通攻击。
    for (int move:{28356,33718,37144,35310}) {
        const auto rows=official_data::OfficialDataStore::instance().repository().load_skill_effects(move);
        CHECK_EQ(rows.size(),move==35310?2:1,"A 官方链长");
        CHECK_EQ(rows[0].effect_id,1506,"A 首段为1506");
        CHECK(rows[0].args==std::vector<int>{move==37144?400:500},"A 单参数切片正确");
        if (move==35310) {
            CHECK_EQ(rows[1].effect_id,1131,"A 混链后段1131");
            CHECK(rows[1].args==std::vector<int>({200,300,300,400}),"A 1131四参未被1506串位");
        }
        for (int side:{0,1}) for (bool first:{true,false}) {
            Fight f(move,side,first);
            sbs_srand(507);
            f.turn(0,1);
            f.check_heal(move==37144?400:500,"A 真实载体 "+std::to_string(move));
            CHECK_EQ(f.healing(1-side),0,"A 不是恢复对手");
            CHECK_EQ(f.b->pet(1-side).hp(),3000-f.damage_to(1-side),"A 对手HP仅受原技能伤害");
            CHECK_EQ(f.ctx().skill_use_seq[side],1,"A 本侧真实使用一次");
            CHECK_EQ(f.ctx().skill_use_seq[1-side],1,"A 对手真实使用一次");
        }
    }
    // B 独立运行时组件表作判据，覆盖全部15种含龙type_id，分别置主/副槽。
    const auto dragons=dragon_ids();
    CHECK_EQ(dragons.size(),15,"B 官方组件表现有15种含龙type_id，变更需重核兼容集合");
    for (int type:dragons) for (int slot:{0,1}) for (int side:{0,1}) {
        std::array<int,2> elements{8,0};
        elements[slot]=type;
        Fight f(kAttr,side,true,elements);
        f.turn();
        f.check_heal(0,"B 龙系门闭 type="+std::to_string(type)+" slot="+std::to_string(slot));
    }
    for (const auto elements:std::vector<std::array<int,2>>{{0,0},{1,0},{8,0},{27,0},
                                                        {102,0},{1,8},{0,27},{102,27}}) {
        for (int slot:elements) {
            const auto parts=ElementalAttributes::componentsOf(slot);
            CHECK(parts.first!=15 && parts.second!=15,"B 独立确认非龙对照");
        }
        Fight f(kAttr,0,true,elements,{15,26}); // 自身含龙不阻止对非龙回血。
        f.turn();
        f.check_heal(500,"B 非龙双槽/复合/空槽");
    }
    // C 真实工厂原样type_id（不是人工把复合属性拆成15）。去魂印以隔离测试变量。
    for (int pet_id:{216,502,2537,1}) {
        BattlePetMessage msg;
        msg.pet_id=pet_id; msg.trust_bar=true;
        msg.chosen_skills_id={10001,10002,10003,kHit,10005};
        msg.numerical_base={80,80,100,100,100,kHp};
        auto q=PetFactory::create_pet(msg);
        q.soulMark=SoulMark{};
        const auto rec=official_data::OfficialDataStore::instance().repository().load_monster(pet_id);
        REQUIRE(rec.has_value());
        CHECK_EQ(q.elementalAttributes[0],rec->type,"C 工厂主槽保留官方type_id");
        CHECK_EQ(q.elementalAttributes[1],rec->secondary_type,"C 工厂副槽保留官方type_id");
        Fight f;
        f.b=std::make_unique<ScenarioBattle>(make_party(carrier(kAttr,300)),make_party(q));
        f.b->start(); f.b->pet(0).hp()=kStartHp;
        f.ctx().event_center_.set_delivery_sink(&f.events);
        f.turn();
        f.check_heal(pet_id==1?500:0,"C 真实工厂龙/水龙/远古龙/草");
    }
    // D 对手先用真实56复制自身属性。体类型不改，临时视图改后同轮1506须立即读到。
    for (int side:{0,1}) for (bool become_dragon:{true,false}) {
        Fight f(kAttr,side,false,become_dragon?std::array<int,2>{8,0}:std::array<int,2>{26,0},
                become_dragon?std::array<int,2>{1,120}:std::array<int,2>{8,0});
        const auto body=f.b->pet(1-side).elementalAttributes;
        f.turn(0,2);
        CHECK(f.b->pet(1-side).elementalAttributes==body,"D 56不改固有本体");
        const int* view=f.ctx().ws.view_elementalAttributes[1-side];
        CHECK_EQ(view[0],f.b->pet(side).elementalAttributes[0],"D 真实复制主槽到位");
        CHECK_EQ(view[1],f.b->pet(side).elementalAttributes[1],"D 真实复制副槽到位");
        f.check_heal(become_dragon?0:500,"D 临时改系立即影响非龙门");
    }
    // E 固定量不是比例/固定500/当前体力；0在位即消费。正式词条编辑入口覆盖。
    for (int amount:{0,1,137,400,777}) {
        Fight f(kAttr,0,true,{8,0},{1,0},amount);
        f.turn();
        f.check_heal(amount,"E 词条固定量 "+std::to_string(amount));
    }
    // F 正常恢复管线：封疗、减疗、增疗、星赎、缺口截断、满血。
    for (int mod:{-100,-50,30,50}) {
        Fight f; f.ctx().heal_mod_pct[0]=mod;
        f.turn(); f.check_heal(500*(100+mod)/100,"F 恢复修正 "+std::to_string(mod));
    }
    for (bool covered:{true,false}) {
        Fight f;
        const auto coverage=covered?coverage_all():coverage_union({State::BATTLE_ROUND_END});
        f.ctx().grant_immunity(0,ImmunityType::HEAL_BLOCK,coverage,0,3,1506);
        f.turn(); f.check_heal(covered?0:500,"F 封疗覆盖必须命中实际时点");
    }
    {
        Fight f;
        REQUIRE(apply_anomaly_raw(&f.ctx(),0,38,3,1)==ApplyAnomalyResult::SUCCESS);
        f.turn(); f.check_heal(650,"F 星赎走正常恢复增强，不旁路");
    }
    for (int missing:{0,30,500}) {
        Fight f; f.b->pet(0).hp()=kHp-missing;
        f.turn(); f.check_heal(missing,"F 满血/缺口截断",kHp-missing);
    }
    // G miss / 受控 / 技能无效（攻击与属性两类盔）不触发；不靠手工调用目标效果。
    for (int move:{kAttr,33718}) for (int kind:{0,1,2}) {
        Fight f(move);
        if (kind==0) { f.b->pet(0).skills[0].must_hit=0; f.b->pet(0).skills[0].accuracy=0; }
        if (kind==1) REQUIRE(apply_anomaly_raw(&f.ctx(),0,8,3,1)==ApplyAnomalyResult::SUCCESS);
        if (kind==2) REQUIRE(core_api().seal_skill(&f.ctx(),1,0,1506,move==kAttr,move!=kAttr,
                            1,0,false,-1,EffectScope::ON_STAGE,false,100,false)>=0);
        f.turn(); f.check_heal(0,"G 未命中/未执行/被盔");
        CHECK_EQ(f.ctx().skill_use_seq[0],kind==1?0:1,"G 被控不算使用，miss/被盔确实使用");
        CHECK_EQ(f.damage_to(1),0,"G 无附加恢复也无技能伤害");
    }
    // H 混链的两个子句独立，且恢复先于1131固伤、再到攻击红伤；龙门不吞后段。
    for (bool dragon:{false,true}) for (bool boosted:{false,true}) {
        Fight f(35310,0,true,dragon?std::array<int,2>{26,0}:std::array<int,2>{8,0});
        if (boosted) REQUIRE(stat_change(&f.ctx(),0,0,1)==StatChangeResult::SUCCESS);
        paused_cast(f);
        CHECK_EQ(f.b->pet(0).hp(),kStartHp,"H 桶前不提前恢复");
        CHECK_EQ(f.b->pet(1).hp(),3000,"H 桶前不提前固伤");
        f.ctx().seed_rng(507); // 在真实效果桶前播种本场RNG，1131是下一抽，1506不应耗随机数。
        f.b->step();
        const int expected_pink=(boosted?300:200)+(507*16807)%101;
        CHECK_EQ(f.b->pet(0).hp(),kStartHp+(dragon?0:500),"H 1506在SKILL_EFFECT已恢复/门闭");
        CHECK_EQ(f.ctx().ws.last_heal_amount[0],dragon?0:500,"H 原生last_heal_amount实得账");
        CHECK_EQ(f.b->pet(1).hp(),3000-expected_pink,"H 同桶1131独立消耗正确参数区间");
        CHECK_EQ(f.ctx().rng().state(),507*16807,"H 1506不引入随机，1131恰一抽");
        f.b->drive();
        f.check_heal(dragon?0:500,"H 混链恢复事件与实得量");
        int hi=-1,pi=-1,ri=-1;
        for (int i=0;i<static_cast<int>(f.events.size());++i) {
            const auto& e=f.events[i];
            if (e.type==EventType::EVENT_HEAL_RESTORED && e.target==0) hi=i;
            if (e.type==EventType::EVENT_TAKE_DAMAGE && e.target==1) {
                if (e.damage_kind==static_cast<int>(DamageKind::FIXED)) pi=i;
                if (e.damage_kind==static_cast<int>(DamageKind::NORMAL)) ri=i;
            }
        }
        CHECK(pi>=0 && ri>pi,"H 1131固伤先于原红伤且各自落地");
        if (!dragon) CHECK(hi>=0 && hi<pi,"H 1506恢复先于同链1131");
    }
    // I 正常阳性后用无1506技能/空过不残留，后续再次使用重新判对手。
    {
        Fight f;
        f.turn(); f.check_heal(500,"I 首次真实阳性");
        f.turn(1); f.check_heal(0,"I 下一普通技能无残留",1100);
        f.turn(-1); f.check_heal(0,"I NONE不恢复",1100);
        f.turn(); f.check_heal(500,"I 第二次真实用技仍按固定量",1100);
    }
    // J 同局双侧各一真实1506；纯属性载体无红伤干扰，各自精确500。
    {
        auto p=carrier(kAttr,300), q=carrier(kAttr,100);
        Fight f;
        f.b=std::make_unique<ScenarioBattle>(make_party(p),make_party(q));
        f.b->start();
        f.b->pet(0).hp()=600; f.b->pet(1).hp()=900;
        f.ctx().event_center_.set_delivery_sink(&f.events);
        f.turn(0,0);
        CHECK_EQ(f.healing(0),500,"J side0独立恢复");
        CHECK_EQ(f.healing(1),500,"J side1独立恢复");
        CHECK_EQ(f.b->pet(0).hp(),1100,"J side0实得");
        CHECK_EQ(f.b->pet(1).hp(),1400,"J side1实得");
    }
    std::cout << "scenario_8960_k507_non_dragon_heal PASS\n";
    return 0;
}
