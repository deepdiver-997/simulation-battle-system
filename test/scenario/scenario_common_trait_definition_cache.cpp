#include <utils/sbs_rand.h>
// 场景：通用特性定义缓存——装配带特性的精灵不再逐个查库。
//
// 背景：PetFactory::create_common_trait_for_pet 此前每局每只带特性的精灵都在全局加载锁
// （definition_load_mutex）下直连数据库查 new_se 一行。整局基准实测（每局重新装配，即
// 服务器 / 训练路径）：装配 12 只带特性的精灵比不带多花约 76us——装配段 p50 从 27.4us
// 涨到 103.8us，整局吞吐 -37%。现在这条定义走 DefinitionCache（与精灵 / 技能 / 魂印 /
// 装备同一套缓存）。
//
// 验证点（都经公开装配入口 PetFactory::create_pet，端到端）：
//   P1 首次装配确实走了缓存加载器（CommonTrait 类未命中计数增加），且落到精灵身上的
//      特性各字段与库中一致（id / effect_id / 特性名 / 等级 / args / 人读描述）。
//   P2 重复装配同样的特性只增命中、不增未命中——即不再查库；精灵身上的特性逐字段与
//      首次装配一致（含 args 向量内容）。
//   P3 查不到的特性 id 不保留：每次装配都重新查库（未命中继续递增），精灵拿到空特性。
//      与定义缓存"只保留完整读"的既有约定一致。
// 口径依据：include/entities/definition_cache.h（LoadedDefinition::complete 语义）、
// src/entities/pet_factory.cpp create_common_trait_for_pet。
#include <entities/definition_cache.h>
#include <entities/pet_factory.h>

#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "scenario_harness.h"

namespace {

// new_se 表 stat=1 的真实行（叶绿 / 流水 / 炎火：effect_id=28，args 两个整数）。
constexpr int kTraits[3] = {1006, 1007, 1008};
constexpr const char* kTraitNames[3] = {"叶绿", "流水", "炎火"};
// 不存在的特性 id（9999 前缀 = 测试数据约定，new_se 无此行）。
constexpr int kMissingTrait = 999900077;
// 装配用的真实精灵与技能（同整局基准的 duel 阵容）。
constexpr int kPetId = 12;
constexpr std::array<int, 5> kSkills{10038, 10057, 10001, 10008, 10009};
constexpr std::array<int, 6> kBase{120, 100, 115, 110, 105, 28800};

struct Totals {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
};

Totals trait_totals() {
    for (const auto& row : definition_cache::statistics()) {
        if (row.kind == definition_cache::Kind::CommonTrait && row.id == -1) {
            return {row.hits, row.misses};
        }
    }
    return {};
}

// 经公开装配入口建一只带指定特性的精灵。
ElfPet assemble(int common_trait_id) {
    BattlePetMessage message;
    message.pet_id = kPetId;
    message.chosen_skills_id = kSkills;
    for (std::size_t i = 0; i < kBase.size(); ++i) {
        message.numerical_base[i] = kBase[i];
    }
    message.common_trait_id = common_trait_id;
    return PetFactory::create_pet(message);
}

bool same_trait(const CommonTrait& a, const CommonTrait& b) {
    return a.id == b.id && a.effect_id == b.effect_id && a.star_level == b.star_level &&
           a.name == b.name && a.description == b.description && a.args == b.args;
}

}  // namespace

int main() {
    if (!PetFactory::initialize_runtime_data()) {
        std::cerr << "failed to init runtime data" << std::endl;
        return 1;
    }

    // ================= P1：首次装配走缓存加载器，字段与库一致 =================
    std::vector<CommonTrait> first;
    {
        const Totals before = trait_totals();
        for (int i = 0; i < 3; ++i) {
            first.push_back(assemble(kTraits[i]).commonTrait);
        }
        const Totals after = trait_totals();
        CHECK(after.misses > before.misses, "首次装配：通用特性定义至少一次未命中（走了加载器）");
    }
    for (int i = 0; i < 3; ++i) {
        const CommonTrait& trait = first[static_cast<std::size_t>(i)];
        CHECK_EQ(trait.id, kTraits[i], "特性 id 原样落到精灵身上");
        CHECK_EQ(trait.effect_id, 28, "三条特性都是 effect 28（属性附加族）");
        CHECK(trait.name == kTraitNames[i], "特性名取 desc 列");
        CHECK_EQ(trait.star_level, 0, "等级取 star_level 列");
        CHECK_EQ(trait.args.size(), std::size_t{2}, "args 解析出两个整数");
        CHECK(!trait.description.empty(), "人读描述取 intro 列");
    }

    // ================= P2：重复装配只增命中、不增未命中 =================
    {
        const Totals before = trait_totals();
        for (int round = 0; round < 3; ++round) {
            for (int i = 0; i < 3; ++i) {
                const CommonTrait again = assemble(kTraits[i]).commonTrait;
                CHECK(same_trait(again, first[static_cast<std::size_t>(i)]),
                      "重复装配的特性逐字段与首次一致");
            }
        }
        const Totals after = trait_totals();
        CHECK_EQ(after.misses, before.misses, "重复装配不得再查库（未命中数不变）");
        CHECK(after.hits > before.hits, "重复装配应命中缓存");
        std::cout << "  [P2] 通用特性重复装配：命中 +" << (after.hits - before.hits) << " 未命中 +"
                  << (after.misses - before.misses) << std::endl;
    }

    // ================= P3：查不到的特性 id 不保留 =================
    {
        const CommonTrait missing = assemble(kMissingTrait).commonTrait;
        CHECK_EQ(missing.id, 0, "查不到的特性 → 精灵拿到空特性");
        CHECK(missing.args.empty() && missing.name.empty(), "空特性不带字段");
        const Totals before = trait_totals();
        (void)assemble(kMissingTrait).commonTrait;
        const Totals after = trait_totals();
        CHECK(after.misses > before.misses, "查不到的特性不进缓存：再次装配仍重新查库");
    }

    // 无特性的装配不受影响（common_trait_id=0 早退，不查库也不进缓存）。
    {
        const Totals before = trait_totals();
        CHECK_EQ(assemble(0).commonTrait.id, 0, "common_trait_id=0 → 空特性");
        const Totals after = trait_totals();
        CHECK_EQ(after.misses, before.misses, "无特性装配不触发查库");
    }

    std::cout << "scenario_common_trait_definition_cache PASS" << std::endl;
    return 0;
}
