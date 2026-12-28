// K506 / 8950–8959：1852 自身提升门双分支，真实 BattleFsm 与三条完整载体链。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets （2026-11-24 私有只读库）。
// 交叉来源 https://news.4399.com/gonglue/seer/tujian/988141.htm
//          https://news.4399.com/gonglue/seer/tujian/969281.htm
// 六槽任一 >0 = 提升态（含命中），门只在1852执行时取一次。负级不等于提升；清强
// 只清正级、不补升；升级不再自清。STAT_CLEAR/STAT_BOOST 均沿正式原语。
// 〔源: resources/moves_lib/common.h:140-153〕
// 〔源: src/primitives/battle_primitives.cpp:1440-1463,1579-1604〕
// 同链验证：28501 前驱1389响应1852自清事件；29463前驱907先反转，1852后清正级；
// 36092前驱1851先控，1852升/清不依赖回合窗。未改旧8410/8680/8830断言或golden。
// 〔源: resources/moves_lib/k454_boost_lost_freeze_window.cpp:140-161〕
// 〔源: resources/moves_lib/mistike_skills.cpp:683-709〕
// 〔源: test/scenario/scenario_8680_k481.cpp:145-157〕
// 〔源: test/scenario/scenario_8830_k495_1851.cpp:179-195〕
// fixture只用stat_change铺设；生产函数不直调。事件观察器只记录、不复刻1852；
// 完整回合后逐槽读取本体/视图与真实事件，防手抄等级绕原语的假绿。
// 可传单个子号8950…8959给本二进制，供语义MUT精确定位；默认全部运行。

#include <array>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <entities/pet_factory.h>
#include <plugin/core_api.h>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Levels = std::array<int, 6>;
using Action = BattleFsm::ActionType;
constexpr int kProtocol = 28501;
constexpr int kRitual = 29463;
constexpr int kDecisive = 36092;
constexpr int kHit = 10004;
constexpr int kHp = 99999;
constexpr Levels kZero{0, 0, 0, 0, 0, 0};
constexpr Levels kOne{1, 1, 1, 1, 1, 1};

struct Observed {
    std::vector<BattleEvent> changed;
    std::vector<BattleEvent> lost;
};
struct Session {
    std::unique_ptr<ScenarioBattle> battle;
    std::shared_ptr<Observed> observed = std::make_shared<Observed>();
};

ElfPet pet(int move, int speed, int delta = -1) {
    // 本库真实载体学习者/第五技归属；fixture刻意不携魂印，隔离技能链。
    const int monster_id = move == kRitual ? 4995 : (move == kDecisive ? 4414 : 4573);
    ElfPet p = make_pet(monster_id, "K506", {move, kHit, kHit, kHit, kHit}, speed, 1, kHp);
    if (delta >= 0) {
        auto monster = official_data::OfficialDataStore::instance().repository().load_monster(4573);
        REQUIRE(monster.has_value());
        p.skills[0] = Skills(move, *monster, {{move, 1852, 0, delta}});
    }
    for (auto& skill : p.skills) {
        skill.accuracy = 100;
        skill.must_hit = 1;
        skill.critical_strike_rate = 0;
    }
    return p;
}

Session solo(int owner = 0, int move = kProtocol, int speed = 300, int delta = -1) {
    auto caster = pet(move, speed, delta);
    auto other = pet(kHit, 200);
    Session s;
    s.battle = std::make_unique<ScenarioBattle>(make_party(owner == 0 ? caster : other),
                                               make_party(owner == 0 ? other : caster));
    s.battle->start();
    return s;
}

void seed(Session& s, int owner, const Levels& levels) {
    auto& c = s.battle->ctx();
    for (int stat = 0; stat < 6; ++stat) {
        REQUIRE(core_api().stat_change(&c, owner, stat,
                                       levels[stat] - c.ability_levels[owner][stat])
                == StatChangeResult::SUCCESS);
    }
    c.event_center_.drain(&c, c.roundCount, c.watcher_valid_id);
    s.observed->changed.clear();
    s.observed->lost.clear();
}

void observe(Session& s) {
    auto& c = s.battle->ctx();
    const auto o = s.observed;
    for (EventType type : {EventType::EVENT_STAT_CHANGED, EventType::EVENT_STAT_BOOSTS_LOST}) {
        c.event_center_.register_watcher(type, 0, c.roundCount, 0, false,
            [o](BattleContext*, const BattleEvent& ev) {
                (ev.type == EventType::EVENT_STAT_CHANGED ? o->changed : o->lost).push_back(ev);
            }, WatcherScope::TEAM, 0);
    }
}

void turn(Session& s, int owner, bool cast = true) {
    auto& b = *s.battle;
    const int round = b.ctx().roundCount;
    b.submit_operation(0, owner == 0 && cast ? Action::SELECT_SKILL : Action::NONE, 0);
    b.submit_operation(1, owner == 1 && cast ? Action::SELECT_SKILL : Action::NONE, 0);
    b.drive();
    CHECK_EQ(b.ctx().roundCount, round + 1, "bounded one-round FSM drive");
}

void check_levels(Session& s, int owner, const Levels& want, const std::string& label) {
    const auto& c = s.battle->ctx();
    for (int stat = 0; stat < 6; ++stat) {
        CHECK_EQ(c.ability_levels[owner][stat], want[stat], label + " body slot=" + std::to_string(stat));
        CHECK_EQ(c.ws.view_levels[owner][stat], want[stat], label + " view slot=" + std::to_string(stat));
    }
}

void check_lost(Session& s, int owner, int slots) {
    CHECK_EQ(s.observed->lost.size(), 1, "一次清强动作只发一条 LOST");
    const auto& ev = s.observed->lost.front();
    CHECK_EQ(ev.actor, -1, "沿1113同款无归因clear原语");
    CHECK_EQ(ev.target, owner, "LOST目标是自己");
    CHECK_EQ(ev.amount, slots, "LOST按实际正槽项数而非等级总和");
    CHECK_EQ(ev.stat_loss_kind, 0, "自清是消除，不是吸取");
}

void immunity(Session& s, int owner, ImmunityType type) {
    s.battle->ctx().grant_immunity(owner, type, coverage_all(), 0, 9, 8950,
                                   false, EffectScope::ON_STAGE, 0, 8950);
}

void test_8950() {
    // 三真实载体加载器逐段核；先做正测，摘除1852时本组必须红。
    auto s = solo();
    observe(s);
    turn(s, 0);
    check_levels(s, 0, kOne, "8950 零态提升含命中，升后不再自清");
    check_levels(s, 1, kZero, "8950 对手不动");
    CHECK_EQ(s.observed->changed.size(), 6, "六次正式等级变化事件");
    for (int stat = 0; stat < 6; ++stat) {
        const auto& ev = s.observed->changed[stat];
        CHECK_EQ(ev.target, 0, "8950 变化目标是自己");
        CHECK_EQ(ev.stat_index, stat, "8950 六槽事件顺序");
        CHECK_EQ(ev.level_delta, 1, "8950 每槽实际提升量");
        CHECK_EQ(ev.level_after, 1, "8950 每槽落地等级");
        CHECK(ev.state == static_cast<int>(State::BATTLE_FIRST_SKILL_EFFECT)
                  || ev.state == static_cast<int>(State::BATTLE_SECOND_SKILL_EFFECT),
              "8950 默认SKILL_EFFECT路由，不偷跑选择期或延后行动末");
    }
    CHECK(s.observed->lost.empty(), "升级分支不发清强事件");
    const std::vector<std::pair<int, std::vector<std::pair<int, std::vector<int>>>>> chains{
        {kProtocol, {{1389, {3, 100, 0}}, {1852, {1}}, {2035, {1, 1, 1}}}},
        {kRitual, {{191, {5}}, {47, {5}}, {907, {2}}, {816, {1}}, {1852, {1}}}},
        {kDecisive, {{1851, {100, 2}}, {1852, {1}}, {191, {4}}, {843, {2, 2}}}},
    };
    auto& repo = official_data::OfficialDataStore::instance().repository();
    for (const auto& [move, want] : chains) {
        const auto got = repo.load_skill_effects(move);
        CHECK_EQ(got.size(), want.size(), "8950 载体链长度");
        for (std::size_t i = 0; i < want.size(); ++i) {
            CHECK_EQ(got[i].effect_id, want[i].first, "8950 实际效果序");
            CHECK(got[i].args == want[i].second, "8950 实际切片无错位");
        }
    }
}

void test_8951() {
    for (int owner : {0, 1}) {
        auto s = solo(owner);
        const Levels negative{-6, -2, -1, 0, -3, -4};
        seed(s, owner, negative);
        seed(s, 1 - owner, Levels{2, 0, 0, 0, 0, 0});
        observe(s);
        turn(s, owner);
        check_levels(s, owner, Levels{-5, -1, 0, 1, -2, -3}, "8951 仅负/零态选升");
        check_levels(s, 1 - owner, Levels{2, 0, 0, 0, 0, 0}, "8951 不以对手提升判门");
        CHECK_EQ(s.observed->changed.size(), 6, "8951 六槽变化");
        CHECK(s.observed->lost.empty(), "8951 非清强分支");
    }
}

void test_8952() {
    // 六槽轮流作为唯一正槽，其余均为负或零；含纯命中提升，不能用总和>0判门。
    for (int owner : {0, 1}) {
        for (int positive = 0; positive < 6; ++positive) {
            auto s = solo(owner);
            Levels initial{-6, -5, -4, -3, -2, -1};
            initial[positive] = 2;
            Levels want = initial;
            want[positive] = 0;
            seed(s, owner, initial);
            observe(s);
            turn(s, owner);
            check_levels(s, owner, want, "8952 混合槽只消正值并保留所有负值");
            check_levels(s, 1 - owner, kZero, "8952 对手无等级改动");
            CHECK_EQ(s.observed->changed.size(), 1, "8952 唯一正槽变化");
            check_lost(s, owner, 1);
        }
    }
}

void test_8953() {
    for (int owner : {0, 1}) {
        for (int speed : {100, 300}) {
            auto s = solo(owner, kProtocol, speed);
            seed(s, owner, Levels{1, 2, 3, 4, 5, 6});
            observe(s);
            turn(s, owner);
            check_levels(s, owner, kZero, "8953 双侧快慢镜像纯正态清强，不补升");
            CHECK_EQ(s.observed->changed.size(), 6, "8953 六槽清除发变化");
            check_lost(s, owner, 6);
        }
    }
}

void test_8954() {
    // 真实28501重复施放：R1升级，R2自清，前驱1389消费同链事件令对侧麻痹。
    for (int owner : {0, 1}) {
        auto s = solo(owner);
        observe(s);
        turn(s, owner);
        check_levels(s, owner, kOne, "8954 首次施放升");
        CHECK(!s.battle->ctx().has_active_abnormal_status(1 - owner, 0), "8954 无LOST不响应");
        turn(s, owner);
        check_levels(s, owner, kZero, "8954 第二次自清不再提升");
        check_lost(s, owner, 6);
        CHECK(s.battle->ctx().has_active_abnormal_status(1 - owner, 0), "8954 同链1389真的响应自清");
        turn(s, owner, false);
        check_levels(s, owner, kZero, "8954 不施放无延迟升级/清强");
        turn(s, owner);
        check_levels(s, owner, kOne, "8954 再施放重新求门");
    }
}

void test_8955() {
    for (int owner : {0, 1}) {
        auto s = solo(owner, kRitual);
        seed(s, owner, Levels{-1, -2, -3, -4, -5, -6});
        observe(s);
        turn(s, owner);
        check_levels(s, owner, kZero, "8955 907先反转，1852读链内新正态后清强");
        check_lost(s, owner, 6);
        CHECK_EQ(s.observed->changed.size(), 12, "8955 六次反转+六次清强");
        for (int stat = 0; stat < 6; ++stat) {
            const auto& reversed = s.observed->changed[stat];
            const auto& cleared = s.observed->changed[6 + stat];
            CHECK_EQ(reversed.stat_index, stat, "8955 前六条逐槽反转事件");
            CHECK_EQ(reversed.level_after, stat + 1, "8955 前驱907真实翻正");
            CHECK_EQ(reversed.level_delta, 2 * (stat + 1), "8955 反转不是清弱后升级");
            CHECK_EQ(cleared.stat_index, stat, "8955 后六条逐槽清强事件");
            CHECK_EQ(cleared.level_after, 0, "8955 1852后置清强");
            CHECK_EQ(cleared.level_delta, -(stat + 1), "8955 消除反转后的正级");
        }
        int zero_pp = 0;
        for (const auto& skill : s.battle->pet(1 - owner).skills) zero_pp += skill.pp == 0;
        CHECK_EQ(zero_pp, 2, "8955 前驱907反转成功随机清2槽PP");
        auto neutral = solo(owner, kRitual);
        turn(neutral, owner);
        check_levels(neutral, owner, kOne, "8955 无下降可反转时1852选升");
    }
}

void test_8956() {
    for (int owner : {0, 1}) {
        auto s = solo(owner, kDecisive);
        observe(s);
        turn(s, owner);
        check_levels(s, owner, kOne, "8956 统御真实攻击链1851后1852升级");
        CHECK(s.battle->ctx().has_round_effects(owner), "8956 同链191/843真窗在");
        CHECK(s.observed->lost.empty(), "8956 升级不发清强");
        s.battle->pet(owner).skills[0].pp = 1;  // 第五技max_pp=1，fixture补PP便于重复施放
        turn(s, owner);
        check_levels(s, owner, kZero, "8956 有回合窗也应按提升态清强");
        check_lost(s, owner, 6);
    }
}

void test_8957() {
    // HIT结构门：miss / 被控 / 命中效果失效 / 属性技能无效，两种等级分支均不偷跑。
    for (int path = 0; path < 4; ++path) {
        for (bool positive : {false, true}) {
            auto s = solo();
            const Levels initial = positive ? Levels{2, 0, 0, -2, 0, 0} : kZero;
            seed(s, 0, initial);
            observe(s);
            if (path == 0) {
                s.battle->pet(0).skills[0].must_hit = 0;
                s.battle->pet(0).skills[0].accuracy = 0;
            } else if (path == 1) {
                REQUIRE(apply_anomaly_raw(&s.battle->ctx(), 0, 6, 1, 1) == ApplyAnomalyResult::SUCCESS);
            } else if (path == 2) {
                // ③层票挂在防御方，消费端是consume_hit_invalid(1-owner)。
                // 〔源: src/entities/skills.cpp:1093-1105〕
                hit_effect_invalid(&s.battle->ctx(), 1, HitInvalidMode::kEffectsOnly, 1, true, 8957);
            } else {
                REQUIRE(seal_skill(&s.battle->ctx(), 1, 0, 8957, true, false, 1) > 0);
            }
            turn(s, 0);
            check_levels(s, 0, initial, "8957 失效/禁行路径保持等级 path=" + std::to_string(path));
            CHECK(s.observed->changed.empty(), "8957 无等级变化事件");
            CHECK(s.observed->lost.empty(), "8957 无清强事件");
            s.battle->pet(0).skills[0].must_hit = 1;
            s.battle->pet(0).skills[0].accuracy = 100;
            turn(s, 0);
            check_levels(s, 0, positive ? Levels{0, 0, 0, -2, 0, 0} : kOne,
                         "8957 失效结束后正常恢复对应分支");
        }
    }
}

void test_8958() {
    for (int owner : {0, 1}) {
        auto s = solo(owner);
        const Levels initial{3, -2, 0, -4, 0, 1};
        seed(s, owner, initial);
        observe(s);
        immunity(s, owner, ImmunityType::STAT_CLEAR);
        turn(s, owner);
        check_levels(s, owner, initial, "8958 免消使自清失败，不能回退升级");
        CHECK(s.observed->changed.empty(), "8958 免消无等级事件");
        CHECK(s.observed->lost.empty(), "8958 免消无LOST，1389不误响应");
        CHECK(!s.battle->ctx().has_active_abnormal_status(1 - owner, 0), "8958 免消无1389麻痹");
        auto blocked = solo(owner);
        seed(blocked, owner, Levels{-1, 0, -2, 0, -3, 0});
        observe(blocked);
        immunity(blocked, owner, ImmunityType::STAT_BOOST);
        turn(blocked, owner);
        check_levels(blocked, owner, Levels{-1, 0, -2, 0, -3, 0}, "8958 封提升沿stat_change");
        CHECK(blocked.observed->changed.empty(), "8958 封提升无变化事件");
        CHECK(blocked.observed->lost.empty(), "8958 封提升不误清强");
        auto unrelated = solo(owner);
        immunity(unrelated, owner, ImmunityType::STAT_CLEAR);
        immunity(unrelated, owner, ImmunityType::STAT_DROP);
        turn(unrelated, owner);
        check_levels(unrelated, owner, kOne, "8958 免消/免弱不挡自升");
        auto clearing = solo(owner);
        seed(clearing, owner, kOne);
        immunity(clearing, owner, ImmunityType::STAT_BOOST);
        turn(clearing, owner);
        check_levels(clearing, owner, kZero, "8958 封提升不挡清强");
    }
}

void test_8959() {
    // 全部真实载体的{0}=1，变档用正式EffectParamOverride而非伪造effect链。
    auto two = solo(0, kProtocol, 300, 2);
    observe(two);
    turn(two, 0);
    check_levels(two, 0, Levels{2, 2, 2, 2, 2, 2}, "8959 行参2实消费，不硬编码1");
    CHECK_EQ(two.observed->changed.size(), 6, "8959 行参2六槽事件");
    auto zero = solo(0, kProtocol, 300, 0);
    observe(zero);
    turn(zero, 0);
    check_levels(zero, 0, kZero, "8959 行参0自然零档，不默认1");
    CHECK(zero.observed->changed.empty(), "8959 零档无伪变化");
    CHECK(zero.observed->lost.empty(), "8959 零档不伪清强");
    auto clear = solo(0, kProtocol, 300, 0);
    seed(clear, 0, Levels{0, 0, 0, 0, 0, 2});
    observe(clear);
    turn(clear, 0);
    check_levels(clear, 0, kZero, "8959 行参0不妨碍有正态清强");
    check_lost(clear, 0, 1);
}
}  // namespace

int main(int argc, char** argv) {
    if (!PetFactory::initialize_runtime_data()) return 1;
    sbs_srand(8950);
    const std::string only = argc > 1 ? argv[1] : "all";
    const std::vector<std::pair<std::string, void (*)()>> cases{
        {"8950", test_8950}, {"8951", test_8951}, {"8952", test_8952},
        {"8953", test_8953}, {"8954", test_8954}, {"8955", test_8955},
        {"8956", test_8956}, {"8957", test_8957}, {"8958", test_8958}, {"8959", test_8959},
    };
    bool ran = false;
    for (const auto& [id, fn] : cases) {
        if (only != "all" && only != id) continue;
        ran = true;
        std::cout << "RUN " << id << std::endl;
        fn();
        std::cout << "PASS " << id << std::endl;
    }
    CHECK(ran, "合法子场景号");
    std::cout << "scenario_8950_k506_1852 PASS\n";
    return 0;
}
