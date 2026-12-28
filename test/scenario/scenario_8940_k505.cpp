// K505 / 8940：2124 条件概率伤害翻倍；真实载体 + 真实FSM，禁止直接调用被测函数。
// 数据 https://github.com/SeerAPI/seer-unity-assets ，双表全链切片见 chains()。
// 契约：自身六槽任一正 OR 对手六槽任一负，仅概率翻一次；掷中当前SkillView×2。
// 〔源: resources/moves_lib/k505_conditional_chance_double.cpp:43-65〕
// 观察器在SKILL_EFFECT/ATTACK_DAMAGE被动桶采样，后者早于rewritten消费；没有生产审计槽。
// 〔源: test/scenario/scenario_8891_k501.cpp:49-69〕
// 独立MINSTD递推预测首个掷点（must_hit/crit=0/NONE排除额外抽样），不是运行期找幸运seed。
// 〔源: test/scenario/scenario_8891_k501.cpp:187〕
// 〔源: test/scenario/scenario_8891_k501.cpp:251〕
// 门矩阵=两侧×先后手×六槽×敌我正负；20%判别两门同中不再次翻概率（50%已饱和不可辨）。
// 存储/视图差分用同刀技能桶前继手术，避开回合首重基抹平；时点腿用正式stat_change。
// 〔源: test/scenario/scenario_8890_k501.cpp:61-68〕
// 〔源: test/scenario/scenario_8890_k501.cpp:228-231〕
// 红伤不是强行精确2倍：字段锁管道 + 公式区间（含浮动），AMP背景独立，烧伤物化/0威力。
// 〔源: include/numerical-calculation/calculation.h:71-87〕
// 命中/命中失效/盔/miss/属性/被控逐型；混链37508的72无效自灭与37194的粉伤独立记账。
// 默认运行全部；可传 chains/gates/chance/pipeline/timing/carriers/lifecycle 单独定位MUT。

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <entities/pet_factory.h>
#include <plugin/core_api.h>
#include "scenario_harness.h"
#include "chance_probe_mode.h"

using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
constexpr int kPure = 37797;
constexpr int kMissChain = 37508;
constexpr int kMixed = 37194;
constexpr int kHp = 50000;
struct Observation {
    int power = -1;
    bool rewritten = false;
    int calls = 0;
    float amp = 0;
    State state = State::FINISHED;
};
std::array<std::array<Observation, 2>, 2> seen{};  // [phase: skill/damage][side]

EffectResult observe(BattleContext* c, const EffectArgs& a) {
    auto& o = seen[a.int_args[1]][a.int_args[0]];
    const int s = a.int_args[0];
    o.power = c->ws.skill_power_view[s].value;
    o.rewritten = c->ws.skill_power_view[s].rewritten;
    o.amp = c->ws.damage_add_pct[s];
    o.state = c->currentState;
    ++o.calls;
    return EffectResult::kOk;
}
void watch(ScenarioBattle& b) {
    auto& c = b.ctx();
    for (int s : {0, 1}) for (int phase : {0, 1}) {
        const std::array<State, 2> states = phase == 0
            ? std::array<State, 2>{State::BATTLE_FIRST_SKILL_EFFECT, State::BATTLE_SECOND_SKILL_EFFECT}
            : std::array<State, 2>{State::BATTLE_FIRST_ATTACK_DAMAGE, State::BATTLE_SECOND_ATTACK_DAMAGE};
        for (State state : states) {
            Effect e(0, 0, s, -1, EffectArgs(std::vector<int>{s, phase}), &observe);
            auto ce = std::make_unique<ContinuousEffect>(e, state, s, -1, c.roundCount);
            c.passive_effects.register_effect(state, s, std::move(ce), c.round_effect_valid_id[s]);
        }
    }
}
int learner(int move) { return move == kMixed ? 3613 : move == kMissChain ? 4670 : 4727; }
ElfPet carrier(int move, int speed, int pct = -1) {
    auto p = make_pet(learner(move), "K505", {move, 10004, 10013, 10004, 10013}, speed, 300, kHp);
    if (pct >= 0) {
        const auto m = official_data::OfficialDataStore::instance().repository().load_monster(learner(move));
        REQUIRE(m.has_value());
        p.skills[0] = Skills(move, *m, std::vector<EffectParamOverride>{{move, 2124, 0, pct}});
    }
    for (auto& s : p.skills) { s.must_hit = true; s.accuracy = 100; s.critical_strike_rate = 0; }
    return p;
}
struct Fight {
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    int owner;
    Fight(int side = 0, bool first = true, int move = kPure, int pct = -1) : owner(side) {
        auto p = carrier(move, first ? 1000 : 10, pct);
        auto q = carrier(kPure, first ? 10 : 1000);
        b = std::make_unique<ScenarioBattle>(make_party(side == 0 ? p : q), make_party(side == 0 ? q : p));
        b->start();
        watch(*b);
        ctx().event_center_.set_delivery_sink(&events);
    }
    BattleContext& ctx() { return b->ctx(); }
    ElfPet& pet(int s) { return b->pet(s); }
};
void level(Fight& f, int side, int stat, int value) {
    f.ctx().ability_levels[side][stat] = value;
    f.ctx().ws.view_levels[side][stat] = value;
}
void turn(Fight& f, int own_skill = 0, int other_skill = -1, bool complete = true) {
    f.events.clear(); seen = {};
    const int r = f.ctx().roundCount;
    const int s0 = f.owner == 0 ? own_skill : other_skill;
    const int s1 = f.owner == 1 ? own_skill : other_skill;
    f.b->submit_operation(0, s0 < 0 ? Action::NONE : Action::SELECT_SKILL, std::max(0, s0));
    f.b->submit_operation(1, s1 < 0 ? Action::NONE : Action::SELECT_SKILL, std::max(0, s1));
    f.b->drive();
    if (complete) CHECK_EQ(f.ctx().roundCount, r + 1, "FSM有界单回合");
}
int damage(Fight& f, bool normal) {
    int total = 0;
    for (const auto& e : f.events) if (e.type == EventType::EVENT_TAKE_DAMAGE
        && e.actor == f.owner && e.target == 1 - f.owner
        && (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) == normal) total += e.amount;
    return total;
}
void expect(Fight& f, int power, bool rewritten, const std::string& why, bool early = true) {
    for (int phase = early ? 0 : 1; phase < 2; ++phase) {
        const auto& o = seen[phase][f.owner];
        CHECK_EQ(o.calls, 1, why + " 单次观测phase=" + std::to_string(phase));
        CHECK_EQ(o.power, power, why + " 当前视图");
        CHECK_EQ(o.rewritten, rewritten, why + " rewritten");
    }
    CHECK_EQ(f.pet(f.owner).skills[0].power, 150, why + " 不改技能静态威力");
}
void band(Fight& f, int power, int amp = 0) {
    const double raw = 0.84 * 300.0 / 100.0 * power + 2.0;
    const int red = damage(f, true);
    const int low = static_cast<int>(std::floor(raw * 217 / 255)) * (100 + amp) / 100 - 2;
    const int high = static_cast<int>(std::floor(raw)) * (100 + amp) / 100 + 2;
    CHECK(red >= low && red <= high, "红伤管线公式带 " + std::to_string(red));
}
std::uint64_t next_rng(std::uint64_t s) { return s * 16807ULL % 2147483647ULL; }
std::uint64_t advance(std::uint64_t s, int n) { while (n-- > 0) s = next_rng(s); return s; }

// 仅测试装置：0=改能力视图，1=正式改等级，2=物化威力，3=改类型视图，4=AMP背景。
// 前继用skill桶（早于载体链）；后继用passive桶（晚于链，仍早于伤害相）。
EffectResult prepare(BattleContext* c, const EffectArgs& a) {
    const int mode = a.int_args[0], side = a.int_args[1], slot = a.int_args[2], v = a.int_args[3];
    if (mode == 0) c->ws.view_levels[side][slot] = v;
    if (mode == 1) REQUIRE(core_api().stat_change(c, side, slot, v) == StatChangeResult::SUCCESS);
    if (mode == 2) c->ws.skill_power_view[side].materialize(v);
    if (mode == 3) c->ws.skill_type_view[side] = v;
    if (mode == 4) c->ws.damage_add_pct[side] += v;
    return EffectResult::kOk;
}
void hook(Fight& f, int mode, int side, int slot, int v, bool before = true) {
    const State state = State::BATTLE_FIRST_SKILL_EFFECT;
    Effect e(0, 0, f.owner, 0, EffectArgs(std::vector<int>{mode, side, slot, v}), &prepare);
    auto ce = std::make_unique<ContinuousEffect>(e, state, f.owner, 1, f.ctx().roundCount);
    if (before) f.ctx().register_skill_effect(state, f.owner, std::move(ce));
    else f.ctx().passive_effects.register_effect(state, f.owner, std::move(ce),
                                                f.ctx().round_effect_valid_id[f.owner]);
}
void no_resident(Fight& f) {
    const std::string dump = f.b->dump();
    std::size_t pos = 0;
    int active = 0;
    while ((pos = dump.find("\"effectId\":2124,", pos)) != std::string::npos) {
        const auto end = dump.find('}', pos);
        const auto entry = dump.substr(pos, end - pos);
        pos = end + 1;
        if (entry.find("\"isRoundEffect\":true") != std::string::npos
            && entry.find("\"actionOneShot\":false") != std::string::npos
            && entry.find("\"isExpired\":false") != std::string::npos) ++active;
    }
    CHECK_EQ(active, 0, "fullstate无2124驻留回合窗");
    CHECK(dump.find("\"sourceEffectId\":2124") == std::string::npos, "无2124规则票");
    CHECK(f.ctx().plugin_storage.empty(), "纯载体不分配任何plugin_storage");
    for (int s : {0, 1}) for (const auto& p : f.ctx().seerRobot[s].elfPets) {
        CHECK(p.on_stage_storage.empty() && p.soulmark_storage.empty(), "无宠级storage");
        CHECK(p.marks.empty(), "不挂印记");
    }
}
void chains() {
    const std::vector<std::pair<int, std::vector<std::pair<int, std::vector<int>>>>> want = {
        {kPure, {{2124, {50}}}}, {kMissChain, {{72, {}}, {2124, {50}}}},
        {kMixed, {{836, {1}}, {2124, {50}}, {1867, {4}}, {939, {3}}}},
    };
    auto& repo = official_data::OfficialDataStore::instance().repository();
    for (const auto& [move, chain] : want) {
        const auto got = repo.load_skill_effects(move);
        CHECK_EQ(got.size(), chain.size(), "真实载体完整链长");
        for (std::size_t i = 0; i < chain.size(); ++i) {
            CHECK_EQ(got[i].effect_id, chain[i].first, "全链顺序");
            CHECK(got[i].args == chain[i].second, "双表切片无错位");
        }
    }
}
void gates() {
    // seed11首抽77：原始50%掷歪，任一正确门开100%必翻。六槽逐一非净和。
    for (int side : {0, 1}) for (bool first : {true, false}) for (int stat = 0; stat < 6; ++stat) {
        for (int kind = 0; kind < 5; ++kind) {
            Fight f(side, first);
            if (kind == 1) level(f, side, stat, 1);
            if (kind == 2) level(f, 1 - side, stat, -1);
            if (kind == 3) level(f, side, stat, -1);
            if (kind == 4) level(f, 1 - side, stat, 1);
            f.ctx().seed_rng(11); turn(f);
            const bool gate = kind == 1 || kind == 2;
            expect(f, gate ? 300 : 150, gate,
                   "门矩阵 side=" + std::to_string(side) + " slot=" + std::to_string(stat)
                       + " kind=" + std::to_string(kind));
            CHECK_EQ(seen[1][side].state, first ? State::BATTLE_FIRST_ATTACK_DAMAGE
                                                : State::BATTLE_SECOND_ATTACK_DAMAGE,
                     "确实遍历先后手两个伤害时点");
            CHECK_EQ(seen[1][1 - side].calls, 0, "不串写对手");
            CHECK(damage(f, true) > 0, "实际红伤落地");
        }
    }
    for (int side : {0, 1}) for (bool self : {true, false}) {
        Fight f(side);
        level(f, self ? side : 1 - side, 0, self ? 1 : -1);
        level(f, self ? side : 1 - side, 1, self ? -6 : 6);
        f.ctx().seed_rng(11); turn(f);
        expect(f, 300, true, "正负共存但净和相反仍任一槽开门");
    }
    // 前继只改视图，强制区分存储判据，不被回合首同步抹平。
    for (bool self : {true, false}) for (bool stored : {true, false}) {
        Fight f;
        const int s = self ? 0 : 1, sign = self ? 1 : -1;
        level(f, s, 5, stored ? sign : 0);
        hook(f, 0, s, 5, stored ? 0 : sign);
        f.ctx().seed_rng(11); turn(f);
        CHECK_EQ(f.ctx().ability_levels[s][5], stored ? sign : 0, "存储保留");
        CHECK_EQ(f.ctx().ws.view_levels[s][5], stored ? 0 : sign, "手术视图确已分离");
        expect(f, stored ? 300 : 150, stored, "门只读能力存储面");
    }
}
void chance() {
    int hits = 0;
    for (unsigned seed = 1; seed <= 24; ++seed) {
        const bool hit = next_rng(seed) % 100 < 50;
        Fight f;
        f.ctx().seed_rng(seed); turn(f);
        expect(f, hit ? 300 : 150, hit, "50%确定种子=" + std::to_string(seed));
        band(f, hit ? 300 : 150);
        CHECK_EQ(f.ctx().rng().state(), advance(seed, hit ? 3 : 2), "50%恰一个掷点+伤害/重算");
        hits += hit;
        Fight g;
        level(g, 0, 5, 1);
        g.ctx().seed_rng(seed); turn(g);
        expect(g, 300, true, "同种子100%分支必翻");
        band(g, 300);
        CHECK_EQ(g.ctx().rng().state(), advance(seed, 2), "100%不耗概率rand");
    }
    CHECK(hits > 0 && hits < 24, "50%种子集包含两结局");
    // 真实行参全50，双门都已饱和，必须参数覆盖20才区分重复翻倍的错误。
    for (int gates = 0; gates < 4; ++gates) for (unsigned seed : {1U, 3U, 7U}) {
        Fight f(0, true, kPure, 20);
        if (gates & 1) level(f, 0, 5, 1);
        if (gates & 2) level(f, 1, 5, -1);
        const int pct = gates ? 40 : 20;
        const bool hit = next_rng(seed) % 100 < static_cast<unsigned>(pct);
        f.ctx().seed_rng(seed); turn(f);
        expect(f, hit ? 300 : 150, hit, "20% OR单翻 gates=" + std::to_string(gates));
        CHECK_EQ(f.ctx().rng().state(), advance(seed, hit ? 3 : 2), "两门合并只掷一次");
    }
    for (int pct : {0, 100, 200}) for (bool gate : {false, true}) {
        Fight f(0, true, kPure, pct);
        if (gate) level(f, 0, 5, 1);
        f.ctx().seed_rng(11); turn(f);
        expect(f, pct ? 300 : 150, pct != 0, "0/100/越100参数短路");
        CHECK_EQ(f.ctx().rng().state(), advance(11, pct ? 2 : 1), "短路不耗概率rand");
    }
}
void chance_split() {
    struct Force2124 final : ChanceResolver {
        explicit Force2124(bool hit) : hit(hit) {}
        bool should_enumerate(const ChancePoint& site) const override {
            return site.kind == ChanceSiteKind::NativeSkill && site.rule_id == 2124;
        }
        int choose(const ChancePoint& site) override {
            ++calls;
            CHECK(site.subsite_id == 0 && site.actor == 0 && site.target == 1,
                  "2124 使用稳定子点和这次攻击的目标");
            CHECK(site.percent == 40 && site.state == State::BATTLE_FIRST_SKILL_EFFECT &&
                  site.draw == ChanceDraw::LegacyModulo, "进入分裂的是条件翻倍后的实际概率");
            return hit;
        }
        bool hit;
        int calls = 0;
    };
    for (bool hit : {false, true}) {
        Fight f(0, true, kPure, 20);
        level(f, 0, 5, 1);
        f.ctx().seed_rng(1);
        Force2124 force(hit);
        auto& replay = f.ctx().binary_chance_replay.emplace();
        replay.weighted_resolver = &force;
        turn(f);
        CHECK_EQ(force.calls, 1, "2124 只分裂一次");
        expect(f, hit ? 300 : 150, hit, "强制分支仍走真实伤害重算");
        CHECK_EQ(f.ctx().rng().state(), advance(1, hit ? 3 : 2), "强制判定仍烧一张旧随机票");
        CHECK_EQ(replay.classified_draws, 1u, "只有一个条件概率票");
        CHECK_EQ(replay.sampled_draws, hit ? 2u : 1u, "红伤波动仍只采样");
        f.ctx().binary_chance_replay.reset();
    }
}
void pipeline() {
    for (int value : {75, 0}) {
        Fight f;
        level(f, 0, 5, 1);
        hook(f, 2, 0, 0, value);
        f.ctx().seed_rng(11); turn(f);
        expect(f, value * 2, true, "当前物化视图乘二含零威力");
        band(f, value * 2);
    }
    {
        Fight f;
        level(f, 0, 5, 1);
        REQUIRE(apply_anomaly_raw(&f.ctx(), 0, 2, 3, 1) == ApplyAnomalyResult::SUCCESS);
        f.ctx().seed_rng(11); turn(f);
        expect(f, 150, true, "物理烧伤先物化75再翻倍150");
        band(f, 150);
    }
    {
        Fight f;
        level(f, 0, 5, 1);
        hook(f, 4, 0, 0, 25);
        f.ctx().seed_rng(11); turn(f);
        expect(f, 300, true, "不是AMP替代威力重算");
        CHECK_EQ(seen[1][0].amp, 25, "既有AMP仅25不被2124加到125");
        band(f, 300, 25);
    }
    {
        Fight f;
        hook(f, 2, 0, 0, -1);
        f.ctx().seed_rng(11); turn(f);
        expect(f, -1, false, "未物化不掷点不写回");
        CHECK_EQ(f.ctx().rng().state(), advance(11, 1), "未物化仅原始伤害抽样");
    }
    // 执行类型视图而非静态技能类型，两方向均测（测试桩，不改载体数据源）。
    for (bool to_attribute : {true, false}) {
        Fight f;
        level(f, 0, 5, 1);
        if (!to_attribute) f.pet(0).skills[0].type = SkillType::Attribute;
        hook(f, 3, 0, 0, static_cast<int>(to_attribute ? SkillType::Attribute : SkillType::Physical));
        f.ctx().seed_rng(11); turn(f);
        expect(f, to_attribute ? 150 : 300, !to_attribute, "按本刀执行类型视图过滤");
        CHECK_EQ(damage(f, true) > 0, !to_attribute, "执行类型决定红伤");
    }
}
void timing() {
    for (bool self : {true, false}) {
        const int s = self ? 0 : 1, sign = self ? 1 : -1;
        // 选择时无门，命中桶前继获得门：本刀立即用100%。
        Fight added;
        hook(added, 1, s, 5, sign);
        added.ctx().seed_rng(11); turn(added);
        expect(added, 300, true, "命中桶前新增门即时生效");
        // 选择时有门，命中桶前继消掉：本刀退回50%并掷歪。
        Fight removed;
        level(removed, s, 5, sign);
        hook(removed, 1, s, 5, -sign);
        removed.ctx().seed_rng(11); turn(removed);
        expect(removed, 150, false, "命中桶前失去门即时生效");
        // 链后继消掉门，已触发的本刀不撤销；防止延迟到伤害相位才重判。
        Fight late;
        level(late, s, 5, sign);
        hook(late, 1, s, 5, -sign, false);
        late.ctx().seed_rng(11); turn(late);
        CHECK_EQ(late.ctx().ability_levels[s][5], 0, "链后正式消级确实落地");
        expect(late, 300, true, "命中时采样不被伤害前清门撤销");
    }
    for (int kind = 0; kind < 5; ++kind) {
        Fight f;
        level(f, 0, 5, 1);
        if (kind == 0) { f.pet(0).skills[0].must_hit = false; f.pet(0).skills[0].accuracy = 0; }
        if (kind == 1) (void)core_api().seal_skill(&f.ctx(), 1, 0, 2124, false, true, 1, 0,
                                                 false, -1, EffectScope::ON_STAGE, false, 100, false);
        // 原语的target是承载票的防御方，不是攻击者；查询消费(1-owner)。
        // 〔源: src/entities/skills.cpp:1100〕〔源: src/primitives/battle_primitives.cpp:1433-1437〕
        if (kind == 2) core_api().hit_effect_invalid(&f.ctx(), 1, HitInvalidMode::kEffectsOnly, 1, false, 0);
        if (kind == 3) REQUIRE(apply_anomaly_raw(&f.ctx(), 0, 6, 1, 1) == ApplyAnomalyResult::SUCCESS);
        if (kind == 4) f.pet(0).skills[0].type = SkillType::Attribute;
        f.ctx().seed_rng(11); turn(f);
        CHECK(!seen[0][0].rewritten && !seen[1][0].rewritten, "无效路径不改威力 kind=" + std::to_string(kind));
        if (kind == 2) {
            CHECK(damage(f, true) > 0, "命中效果失效保留基础红伤");
            band(f, 150);
        } else CHECK_EQ(damage(f, true), 0, "miss/盔/被控/属性无红伤");
        no_resident(f);
    }
}
void carriers() {
    for (int move : {kPure, kMissChain, kMixed}) for (int side : {0, 1}) for (bool first : {true, false}) {
        Fight f(side, first, move);
        level(f, side, 5, 1);
        const int hp = f.pet(side).hp();
        f.ctx().seed_rng(11); turn(f);
        expect(f, 300, true, "真实载体完整链 move=" + std::to_string(move));
        band(f, 300);
        CHECK_EQ(f.pet(side).hp(), hp, "命中不触发72自灭，混链满血回复钳顶");
        if (move == kMixed) CHECK(damage(f, false) > 0, "1867/939粉伤支并发而不混红伤账");
        else CHECK_EQ(damage(f, false), 0, "纯载体/72命中腿无粉伤");
    }
    {
        Fight f(0, true, kMissChain);
        level(f, 0, 5, 1);
        f.pet(0).skills[0].must_hit = false;
        f.pet(0).skills[0].accuracy = 0;
        f.ctx().seed_rng(11); turn(f, 0, -1, false);
        CHECK_EQ(f.pet(0).hp(), 0, "37508真实72无效支自灭");
        CHECK_EQ(damage(f, true), 0, "混链miss无2124补红伤");
        CHECK(!seen[1][0].rewritten, "混链miss未翻倍");
    }
    for (bool first : {true, false}) {
        Fight f(0, first);
        level(f, 0, 5, 1); level(f, 1, 5, -1);
        f.ctx().seed_rng(11); turn(f, 0, 0);
        CHECK_EQ(seen[1][0].power, 300, "镜像侧0两门同中只×2");
        CHECK(seen[1][0].rewritten, "侧0已改写");
        const bool other_hit = next_rng(advance(11, first ? 2 : 0)) % 100 < 50;
        CHECK_EQ(seen[1][1].power, other_hit ? 300 : 150, "镜像侧1原始50%按实际出手序独立预测");
        CHECK_EQ(seen[1][1].rewritten, other_hit, "侧1不借用侧0的门");
    }
}
void lifecycle() {
    Fight f;
    level(f, 0, 5, 1);
    f.ctx().seed_rng(11); turn(f);
    expect(f, 300, true, "首刀开门");
    no_resident(f);
    level(f, 0, 5, 0);
    f.ctx().seed_rng(11); turn(f);
    expect(f, 150, false, "次刀重评门，不残留翻倍");
    no_resident(f);
    f.b->submit_operation(0, Action::CHOOSE_PET, 1);
    f.b->submit_operation(1, Action::NONE, 0);
    f.b->drive();
    CHECK_EQ(f.ctx().on_stage[0], 1, "真实换宠");
    watch(*f.b);
    f.ctx().seed_rng(11); turn(f, 1);
    CHECK(!seen[1][0].rewritten, "替补普通技能无残留翻倍");
    no_resident(f);
}
}  // namespace

int main(int argc, char** argv) {
    if (!PetFactory::initialize_runtime_data()) return 1;
    sbs_srand(505);
    const std::string group = argc > 1 ? argv[1] : "all";
    if (group == "all" || group == "chains") chains();
    if (group == "all" || group == "gates") gates();
    if (group == "all" || group == "chance") chance();
    if ((group == "all" || group == "chance") && run_chance_probes()) chance_split();
    if (group == "all" || group == "pipeline") pipeline();
    if (group == "all" || group == "timing") timing();
    if (group == "all" || group == "carriers") carriers();
    if (group == "all" || group == "lifecycle") lifecycle();
    const int completed_checks = g_scenario_checks;
    CHECK(completed_checks > 0, "分组确实运行非空场景");
    std::cout << "scenario_8940_k505 PASS group=" << group << '\n';
    return 0;
}
