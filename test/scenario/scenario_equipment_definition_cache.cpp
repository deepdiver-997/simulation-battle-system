#include <utils/sbs_rand.h>
// 场景：装备线定义缓存——开局解析穿戴清单不再逐件查库。
//
// 背景：BattleContext::resolve_equipment 此前每局对每个穿戴件直连 repository 查
// equip / custom_equip_stats，对每个套装查 suit（带两套四件套时开局约 650us）。现在
// 这三类只读定义走 DefinitionCache（与精灵 / 技能 / 魂印定义同一套缓存）。
//
// 验证点：
//   P1 首次解析确实走了缓存加载器：三类定义各至少记一次未命中；解析结果不变
//      （462 影翼裁决 4 件激活、3 件不激活）。
//   P2 再解析同一清单只增命中、不增未命中——即不再查库；激活套装与在场精灵面板
//      同首次解析逐项一致（圣芒佑界成套的数值行也在内）。
//   P3 查不到的部件不保留：每次解析都重新查库（未命中继续递增）。与定义缓存
//      "只保留完整读" 的既有约定一致——先植入行再读的用例（scenario_086 P6）靠这
//      一点看到新行。
// 口径依据：include/entities/definition_cache.h（LoadedDefinition::complete 语义）、
// src/entities/suit.cpp resolve_equipment。
#include <entities/definition_cache.h>
#include <entities/pet_factory.h>

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

#include "scenario_harness.h"

namespace {

// 影翼裁决 4 部件（suit 表 462 cloths，equip 表逐件可查；同 scenario_086）。
constexpr int kYingyiPieces[4] = {1301099, 1301100, 1301101, 1301102};
// 圣芒佑界套装 4 部件（suit 表 476）：首件 1301154 上带 per_suit 数值行——成套后
// 背包内全部精灵攻击/特攻/防御/特防/速度 +80、体力 +100（custom_equip_stats）。
constexpr int kShengmangPieces[4] = {1301154, 1301155, 1301156, 1301157};
constexpr int kShengmangDelta[6] = {80, 80, 80, 80, 80, 100};
// 不存在的部件（9999 前缀 = 测试数据约定，equip 表无此行）。
constexpr int kMissingItem = 999900077;

constexpr std::array<definition_cache::Kind, 3> kEquipKinds{
    definition_cache::Kind::Equip, definition_cache::Kind::Suit,
    definition_cache::Kind::EquipStat};

struct Totals {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
};

// 某一类定义的汇总计数（id == -1 的那一行）。
Totals totals(definition_cache::Kind kind) {
    for (const auto& row : definition_cache::statistics()) {
        if (row.kind == kind && row.id == -1) return {row.hits, row.misses};
    }
    return {};
}

std::array<Totals, kEquipKinds.size()> all_totals() {
    std::array<Totals, kEquipKinds.size()> out{};
    for (std::size_t i = 0; i < kEquipKinds.size(); ++i) out[i] = totals(kEquipKinds[i]);
    return out;
}

// 一次开局的解析结果：双方激活套装 + 在场精灵六维基线。
struct Snapshot {
    std::array<std::vector<int>, 2> active_suits;
    std::array<std::vector<int>, 2> worn;
    std::array<std::array<int, 6>, 2> base{};
};

bool same_panel(const Snapshot& a, const Snapshot& b) {
    for (int side = 0; side < 2; ++side) {
        for (int i = 0; i < 6; ++i) {
            if (a.base[side][static_cast<std::size_t>(i)] != b.base[side][static_cast<std::size_t>(i)]) {
                return false;
            }
        }
    }
    return true;
}

constexpr NumericalPropertyIndex kStats[6] = {
    NumericalPropertyIndex::PHYSICAL_ATTACK, NumericalPropertyIndex::SPECIAL_ATTACK,
    NumericalPropertyIndex::DEFENSE,        NumericalPropertyIndex::SPECIAL_DEFENSE,
    NumericalPropertyIndex::SPEED,          NumericalPropertyIndex::HP};

Snapshot open(const std::array<std::vector<int>, 2>& equipment) {
    const auto pet = scenario::make_pet(0, "穿戴着",
                                        {10001, 10001, 10001, 10001, 10001},
                                        /*speed=*/100, /*atk=*/100, /*hp=*/5000);
    scenario::ScenarioBattle battle(scenario::make_party(pet), scenario::make_party(pet), {}, {},
                                    equipment);
    Snapshot snap;
    for (int side = 0; side < 2; ++side) {
        snap.active_suits[static_cast<std::size_t>(side)] =
            battle.ctx().active_suits[static_cast<std::size_t>(side)];
        snap.worn[static_cast<std::size_t>(side)] =
            battle.ctx().worn_equipment[static_cast<std::size_t>(side)];
        for (std::size_t i = 0; i < 6; ++i) {
            snap.base[static_cast<std::size_t>(side)][i] =
                battle.ctx().getPet(side).numericalBase[kStats[i]];
        }
    }
    return snap;
}

std::vector<int> four_pieces() { return {1301099, 1301100, 1301101, 1301102}; }
std::vector<int> three_pieces() { return {1301099, 1301100, 1301101}; }
std::vector<int> shengmang() { return {1301154, 1301155, 1301156, 1301157}; }

}  // namespace

int main() {
    if (!PetFactory::initialize_runtime_data()) {
        std::cerr << "failed to init runtime data" << std::endl;
        return 1;
    }

    // ================= P1：首次解析走缓存加载器，结果不变 =================
    Snapshot first;
    Snapshot first_statted;
    {
        const auto before = all_totals();
        first = open({four_pieces(), three_pieces()});
        for (std::size_t i = 0; i < kEquipKinds.size(); ++i) {
            const auto after = totals(kEquipKinds[i]);
            std::cerr << "  [P1] kind=" << static_cast<int>(kEquipKinds[i])
                      << " misses +" << (after.misses - before[i].misses)
                      << " hits +" << (after.hits - before[i].hits) << '\n';
            CHECK(after.misses > before[i].misses, "首次解析：装备/套装/数值行定义各至少一次未命中");
        }
        first_statted = open({shengmang(), three_pieces()});
    }
    for (std::size_t i = 0; i < 6; ++i) {
        CHECK_EQ(first_statted.base[0][i] - first.base[0][i], kShengmangDelta[i],
                 "圣芒佑界成套：数值行照常落到在场精灵面板");
        CHECK_EQ(first_statted.base[1][i], first.base[1][i], "对方（3 件影翼）面板不受影响");
    }
    CHECK_EQ(first.active_suits[0].size(), std::size_t{1}, "4 件应激活 462");
    CHECK_EQ(first.active_suits[0][0], 462, "激活的应是 462");
    CHECK(first.active_suits[1].empty(), "3 件不应激活");
    CHECK(first.worn[0] == four_pieces() && first.worn[1] == three_pieces(),
          "穿戴清单原样落到上下文");

    // ================= P2：再解析同一清单只增命中、不增未命中 =================
    {
        const auto before = all_totals();
        const Snapshot second = open({four_pieces(), three_pieces()});
        const Snapshot third = open({four_pieces(), three_pieces()});
        const Snapshot second_statted = open({shengmang(), three_pieces()});
        for (std::size_t i = 0; i < kEquipKinds.size(); ++i) {
            const auto after = totals(kEquipKinds[i]);
            CHECK_EQ(after.misses, before[i].misses, "再解析同一清单不得再查库（未命中数不变）");
            CHECK(after.hits > before[i].hits, "再解析同一清单应命中缓存");
        }
        CHECK(second.active_suits == first.active_suits && third.active_suits == first.active_suits,
              "激活套装不因走缓存而变");
        CHECK(second.worn == first.worn && third.worn == first.worn, "穿戴清单不因走缓存而变");
        CHECK(same_panel(second, first) && same_panel(third, first), "无数值行部件：面板逐项一致");
        CHECK(second_statted.active_suits == first_statted.active_suits &&
                  same_panel(second_statted, first_statted),
              "带数值行的套装：面板经缓存后与首次解析逐项一致");
        std::cout << "  [P2] 三类定义重复解析：命中递增、未命中不变" << std::endl;
    }

    // ================= P3：查不到的部件不保留 =================
    {
        const std::array<std::vector<int>, 2> with_missing{std::vector<int>{kMissingItem},
                                                          std::vector<int>{kMissingItem}};
        Totals previous = totals(definition_cache::Kind::Equip);
        open(with_missing);
        Totals after_first = totals(definition_cache::Kind::Equip);
        CHECK(after_first.misses > previous.misses, "不存在的部件：首次解析记未命中");
        open(with_missing);
        const Totals after_second = totals(definition_cache::Kind::Equip);
        CHECK(after_second.misses > after_first.misses,
              "不存在的部件不进缓存：再次解析仍重新查库");
    }

    std::cout << "scenario_equipment_definition_cache PASS" << std::endl;
    return 0;
}
