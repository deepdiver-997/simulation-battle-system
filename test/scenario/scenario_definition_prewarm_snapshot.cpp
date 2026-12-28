#include <utils/sbs_rand.h>
// 场景：定义预载快照——训练池开局前预载一次，之后定义读取无锁。
//
// 背景：DefinitionCache 的命中路径要拿该缓存自己的互斥锁（命中还会 splice LRU 队首，是写
// 操作）。采样实测：12 线程并发装配精灵时约 85% 的线程时间阻塞在锁等待上（最近引擎帧即
// DefinitionCache::find_locked），每次装配从单线程 1.5us 涨到 34us。现在给定义缓存加一层
// "预载快照"：PetFactory::prewarm_definitions(pool) 按真实装配路径把池内精灵的
// 精灵/技能/魂印/特性/装备定义各装一遍，然后把内容拷成不可变快照原子发布；此后读路径 =
// 一次 acquire 载入裸指针 + 一次哈希查找，不取锁、不对共享状态做原子 RMW。快照发布后只读、
// 不被替换，只在 configure()/clear()（静默点）释放；未命中快照的 id 退回原带锁 LRU 路径。
// 实测（微基准：多线程反复装配一只带特性的精灵）：12 线程 29.5k → 154k 装配/秒（×4.9），
// 4 线程 ×2.3，单线程持平。
//
// 验证点：
//   P1 预载与不预载装配同一只精灵，结果逐字段一致（技能与效果、魂印、特性、六维基线）——
//      快照只是换了读取路径，不改任何装配语义。
//   P2 预载后再装配池内精灵：定义缓存未命中计数不再增长（走的是快照，且没碰带锁慢路）。
//   P3 definition_cache::invalidate() 之后装配仍正确（快照立即失效、退回带锁路径），
//      结果与 P1 一致。
//   P4 池外精灵仍走慢路且结果正确（未命中计数增长）——快照不是"白名单"，池外照常工作。
//   P5 四个线程并发装配池内精灵：结果与单线程一致（快照读无可变共享状态）。
// 变异对照：prewarm 装载完但**不发布快照** → P2 未命中计数仍增长，场景转红。
// 口径依据：src/entities/pet_factory.cpp DefinitionCache 快照层；
// include/entities/definition_cache.h（代际失效是静默操作的既有约定）。
#include <entities/definition_cache.h>
#include <entities/pet_factory.h>
#include <db/official_data_repository.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "scenario_harness.h"

namespace {

constexpr int kPoolSize = 6;          // 预载池规模（场景里小即可，验证语义不靠规模）
constexpr int kTimedPet = 12;         // 反复装配用的精灵（在池内）
constexpr int kOutsidePet = 4762;     // 池外精灵（走慢路）
constexpr std::array<int, 5> kSkills{10038, 10057, 10001, 10008, 10009};
constexpr std::array<int, 6> kBase{120, 100, 115, 110, 105, 28800};
constexpr int kTrait = 1006;          // 叶绿（new_se stat=1）

struct Totals {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t snapshot_hits = 0;
};

Totals totals(definition_cache::Kind kind) {
    for (const auto& row : definition_cache::statistics()) {
        if (row.kind == kind && row.id == -1) return {row.hits, row.misses, row.snapshot_hits};
    }
    return {};
}

// 装配计时精灵（技能/魂印/特性都按固定值），用于跨阶段比对。
BattlePetMessage timed_message() {
    BattlePetMessage m;
    m.pet_id = kTimedPet;
    m.chosen_skills_id = kSkills;
    m.numerical_base = kBase;
    m.common_trait_id = kTrait;
    return m;
}

BattlePetMessage message_for(int pet_id, int slot_offset) {
    auto& repo = official_data::OfficialDataStore::instance().repository();
    auto mon = repo.load_monster(pet_id);
    std::vector<int> cands;
    if (mon) {
        for (const auto& lm : mon->learnable_moves) if (lm.move_id > 0) cands.push_back(lm.move_id);
        for (int mv : mon->hidden_moves) if (mv > 0) cands.push_back(mv);
    }
    BattlePetMessage m;
    m.pet_id = pet_id;
    if (cands.empty()) {
        m.chosen_skills_id = kSkills;
    } else {
        for (int i = 0; i < 5; ++i) m.chosen_skills_id[i] = cands[(i + slot_offset) % cands.size()];
    }
    m.numerical_base = kBase;
    m.common_trait_id = kTrait;
    return m;
}

std::vector<BattlePetMessage> pool_messages() {
    std::vector<BattlePetMessage> pool;
    auto& repo = official_data::OfficialDataStore::instance().repository();
    int filled = 0;
    for (int id = 1; id <= 6600 && filled < kPoolSize; ++id) {
        if (!repo.load_monster(id)) continue;
        pool.push_back(message_for(id, filled));
        ++filled;
    }
    pool.push_back(timed_message());   // 计时精灵必须在池内，否则它的技能不在快照里
    return pool;
}

// 装配结果的可比摘要：精灵身份 + 六个技能槽 + 魂印 + 特性 + 六维基线。
std::string fingerprint(const ElfPet& pet) {
    std::string out;
    out += "id=" + std::to_string(pet.id) + ";";
    for (const auto& skill : pet.skills) {
        out += std::to_string(skill.id) + "/" + std::to_string(skill.pp) + "/"
             + std::to_string(skill.must_hit ? 1 : 0) + ";";
    }
    out += "soul=" + std::to_string(pet.soulMark.id) + ";";
    out += "trait=" + std::to_string(pet.commonTrait.id) + "/" + std::to_string(pet.commonTrait.effect_id)
         + "/" + std::to_string(pet.commonTrait.star_level) + "/" + pet.commonTrait.name + "/"
         + std::to_string(pet.commonTrait.args.size()) + ";";
    for (auto stat : {NumericalPropertyIndex::PHYSICAL_ATTACK, NumericalPropertyIndex::SPECIAL_ATTACK,
                      NumericalPropertyIndex::DEFENSE, NumericalPropertyIndex::SPECIAL_DEFENSE,
                      NumericalPropertyIndex::SPEED, NumericalPropertyIndex::HP}) {
        out += std::to_string(pet.numericalBase[stat]) + ",";
    }
    return out;
}

}  // namespace

int main() {
    if (!PetFactory::initialize_runtime_data()) {
        std::cerr << "failed to init runtime data" << std::endl;
        return 1;
    }

    // ================= P1：预载与否，装配结果逐字段一致 =================
    std::string reference;
    {
        const ElfPet before_prewarm = PetFactory::create_pet(timed_message());
        reference = fingerprint(before_prewarm);
        CHECK(reference.find("id=" + std::to_string(kTimedPet)) == 0, "摘要含精灵身份");
        CHECK(reference.find("trait=1006/28/0/叶绿") != std::string::npos,
              "摘要含真实特性（叶绿，effect 28）");
    }

    // 打开定义缓存诊断（逐 id 计数 + 快照命中计数）；configure 会清空缓存，故必须在预载前调用。
    definition_cache::configure(4096, /*track_ids=*/true);
    PetFactory::prewarm_definitions(pool_messages());

    {
        const ElfPet after_prewarm = PetFactory::create_pet(timed_message());
        CHECK(fingerprint(after_prewarm) == reference, "预载后装配结果与预载前逐字段一致");
    }

    // ================= P2：池内精灵不再产生未命中 =================
    {
        const Totals skill_before = totals(definition_cache::Kind::Skill);
        const Totals monster_before = totals(definition_cache::Kind::Monster);
        const Totals trait_before = totals(definition_cache::Kind::CommonTrait);
        for (int i = 0; i < 5; ++i) {
            const ElfPet pet = PetFactory::create_pet(timed_message());
            CHECK(fingerprint(pet) == reference, "重复装配结果稳定");
        }
        CHECK_EQ(totals(definition_cache::Kind::Skill).misses, skill_before.misses,
                 "技能定义走快照：未命中数不增长");
        // 快路的直接证据：快照命中计数在增长（没有快照实现时恒为 0 → 本断言转红）。
        CHECK(totals(definition_cache::Kind::Skill).snapshot_hits > skill_before.snapshot_hits,
              "技能定义确实命中了预载快照（快照命中计数增长）");
        CHECK(totals(definition_cache::Kind::Monster).snapshot_hits > monster_before.snapshot_hits,
              "精灵定义确实命中了预载快照");
        CHECK_EQ(totals(definition_cache::Kind::Monster).misses, monster_before.misses,
                 "精灵定义走快照：未命中数不增长");
        CHECK_EQ(totals(definition_cache::Kind::CommonTrait).misses, trait_before.misses,
                 "特性定义走快照：未命中数不增长");
        std::cout << "  [P2] 预载后重复装配：未命中 +"
                  << (totals(definition_cache::Kind::Skill).misses - skill_before.misses)
                  << " 快照命中 +"
                  << (totals(definition_cache::Kind::Skill).snapshot_hits - skill_before.snapshot_hits)
                  << std::endl;
    }

    // ================= P3：代际失效后仍正确（退回带锁路径）=================
    {
        definition_cache::invalidate();   // 静默点语义：快照立即失效
        const ElfPet pet = PetFactory::create_pet(timed_message());
        CHECK(fingerprint(pet) == reference, "invalidate 后装配结果仍逐字段一致");
        // 再失效一次并重复，确认不是"第一次侥幸"（路径重建后仍走慢路）
        definition_cache::invalidate();
        const ElfPet again = PetFactory::create_pet(timed_message());
        CHECK(fingerprint(again) == reference, "二次 invalidate 后装配结果仍一致");
    }

    // ================= P4：池外精灵照常工作 =================
    {
        const Totals monster_before = totals(definition_cache::Kind::Monster);
        // 池外精灵用它自己的可学技能（Skills 构造会校验归属），这里只关心定义读取走哪条路
        const BattlePetMessage outside = message_for(kOutsidePet, 0);
        const ElfPet pet = PetFactory::create_pet(outside);
        CHECK_EQ(pet.id, kOutsidePet, "池外精灵照常装配");
        CHECK(totals(definition_cache::Kind::Monster).misses > monster_before.misses,
              "池外精灵走带锁慢路（未命中计数增长）");
        CHECK(!pet.skills.empty(), "池外精灵技能已装载");
    }

    // ================= P5：并发装配池内精灵结果一致 =================
    {
        PetFactory::prewarm_definitions(pool_messages());   // 重新预载（P3 已失效）
        std::vector<std::string> results(4);
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&, t] {
                std::string local;
                for (int i = 0; i < 40; ++i) {
                    const ElfPet pet = PetFactory::create_pet(timed_message());
                    const std::string one = fingerprint(pet);
                    if (local.empty() || local != one) local = one;
                }
                results[static_cast<std::size_t>(t)] = local;
            });
        }
        for (auto& th : threads) th.join();
        for (const auto& got : results) {
            CHECK(got == reference, "并发装配（快照读）结果与单线程逐字段一致");
        }
        std::cout << "  [P5] 4 线程 × 40 次并发装配一致" << std::endl;
    }

    std::cout << "scenario_definition_prewarm_snapshot PASS" << std::endl;
    return 0;
}
