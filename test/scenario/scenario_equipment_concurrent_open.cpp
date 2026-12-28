#include <utils/sbs_rand.h>
// 场景：多线程并发开局解析穿戴清单——共享 SQLite 连接上的查询必须串行化。
//
// 背景：OfficialDataRepository 全进程共用一个只读 sqlite 连接。此前各查询方法直接在
// 连接上 prepare / step / finalize，没有任何互斥；多线程同时开带装备的对局会在 sqlite
// 内部损坏堆并段错误（4 线程实测 3/3）。现在 Statement 在连接级持锁，全部查询经它。
//
// 判定：4 个线程各连续构造 kOpens 局穿戴同一份清单的对局（影翼裁决四件套 + 圣芒佑界
// 四件套〔带数值行〕+ 一个不存在的部件，覆盖 equip / suit / custom_equip_stats 三条查询），
// 把每局的
// 解析结果（激活套装 + 在场精灵面板）记成摘要。要求：
//   · 进程不崩；
//   · 全部线程的全部对局摘要只有一种；
//   · 该摘要与随后单线程下解析同一清单的结果一致。
// 第一轮就在缓存未命中的状态下并发查库——正是原先崩溃的路径；不存在的部件永远不进
// 缓存，之后每一局都在并发查库。摘除连接级锁后本场景以段错误 / 堆损坏退出。
// 各线程还会并发构造精灵（夹具用的 Skills(int id) 不经定义缓存、直接装载）：连击规则 /
// 选择期路由这两个"装载一次"的入口整段持连接锁，后来者不会读到装载中间态——摘掉那把
// 锁后本场景偶发抛 "custom_skill_combo_rules 装载失败"（实测约 1/5）。
// 口径依据：src/db/official_data_repository.cpp（Statement 持连接级锁；两个惰性装载入口
// 同锁）。
#include <entities/pet_factory.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "scenario_harness.h"

namespace {

// 影翼裁决 4 部件（suit 表 462）、圣芒佑界 4 部件（suit 表 476，首件带数值行：成套后
// 背包内精灵攻/特攻/防/特防/速 +80、体力 +100）、一个不存在的部件（9999 前缀 = 测试
// 数据约定）。同 scenario_086 与 scenario_equipment_definition_cache。
constexpr int kYingyiPieces[4] = {1301099, 1301100, 1301101, 1301102};
constexpr int kShengmangPieces[4] = {1301154, 1301155, 1301156, 1301157};
constexpr int kMissingItem = 999900077;

constexpr int kThreads = 4;
constexpr int kOpens = 80;   // 每线程开局数

constexpr NumericalPropertyIndex kStats[6] = {
    NumericalPropertyIndex::PHYSICAL_ATTACK, NumericalPropertyIndex::SPECIAL_ATTACK,
    NumericalPropertyIndex::DEFENSE,        NumericalPropertyIndex::SPECIAL_DEFENSE,
    NumericalPropertyIndex::SPEED,          NumericalPropertyIndex::HP};

std::vector<int> worn() {
    std::vector<int> items{1301099, 1301100, 1301101, 1301102};
    items.insert(items.end(), kShengmangPieces, kShengmangPieces + 4);
    items.push_back(kMissingItem);
    return items;
}

// 一次开局的解析结果摘要：双方激活套装 + 在场精灵六维基线。
std::string open_summary() {
    const auto pet = scenario::make_pet(0, "穿戴着",
                                        {10001, 10001, 10001, 10001, 10001},
                                        /*speed=*/100, /*atk=*/100, /*hp=*/5000);
    const std::array<std::vector<int>, 2> equipment{worn(), worn()};
    scenario::ScenarioBattle battle(scenario::make_party(pet), scenario::make_party(pet), {}, {},
                                    equipment);
    std::string out;
    for (int side = 0; side < 2; ++side) {
        for (const int suit : battle.ctx().active_suits[static_cast<std::size_t>(side)]) {
            out += std::to_string(suit) + ",";
        }
        out += "|";
        for (const auto& stat : kStats) {
            out += std::to_string(battle.ctx().getPet(side).numericalBase[stat]) + ",";
        }
        out += "||";
    }
    return out;
}

struct WorkerResult {
    int opens = 0;
    std::vector<std::string> distinct;   // 该线程见过的不同摘要
};

WorkerResult worker() {
    WorkerResult result;
    for (int i = 0; i < kOpens; ++i) {
        const std::string summary = open_summary();
        ++result.opens;
        if (std::find(result.distinct.begin(), result.distinct.end(), summary) == result.distinct.end()) {
            result.distinct.push_back(summary);
        }
    }
    return result;
}

}  // namespace

int main() {
    if (!PetFactory::initialize_runtime_data()) {
        std::cerr << "failed to init runtime data" << std::endl;
        return 1;
    }

    // 第一轮直接并发（定义缓存尚冷）：不在单线程下预热。
    std::vector<WorkerResult> results;
    {
        std::vector<std::thread> pool;
        std::vector<WorkerResult> slot(static_cast<std::size_t>(kThreads));
        for (int t = 0; t < kThreads; ++t) {
            pool.emplace_back([t, &slot] { slot[static_cast<std::size_t>(t)] = worker(); });
        }
        for (auto& thread : pool) thread.join();
        results = std::move(slot);
    }

    int opens = 0;
    std::vector<std::string> distinct;
    for (const auto& result : results) {
        opens += result.opens;
        for (const auto& summary : result.distinct) {
            if (std::find(distinct.begin(), distinct.end(), summary) == distinct.end()) {
                distinct.push_back(summary);
            }
        }
    }
    CHECK_EQ(opens, kThreads * kOpens, "全部线程跑满开局数");
    CHECK_EQ(distinct.size(), std::size_t{1}, "并发开局的解析结果只有一种（不串、不损坏）");

    // 单线程下解析同一清单，必须与并发结果一致。
    const std::string reference = open_summary();
    CHECK(distinct[0] == reference, "并发解析结果与单线程解析一致");
    // 裸面板 = 100/100/100/100/100/5000；摘要形如 "462,476,|180,180,180,180,180,5100,||…"。
    CHECK(reference.rfind("462,476,|180,180,180,180,180,5100,||", 0) == 0,
          "两套四件套在并发开局中照常激活，圣芒佑界数值行照常落面板");

    std::cout << "scenario_equipment_concurrent_open PASS (" << opens << " 次并发开局，摘要 "
              << distinct[0] << ")" << std::endl;
    return 0;
}
