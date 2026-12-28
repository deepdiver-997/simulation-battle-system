#include <utils/sbs_rand.h>
// 场景：效果节点核复用——注册内容未变时不再为节点新建核。
//
// 背景：ContinuousEffect 的核（Effect + 时点 + owner + 持续回合）自 P2 起是不可变共享
// 对象，但注册路径此前每次都重新 make_shared 一个核并拷贝参数向量。高阶对局每回合
// 145 次堆分配里有 91 次来自三处注册：魂印常驻节点每回合由更新器桶重注册、技能每次
// 使用经 on_selected 与 register_branch 注册。现在每个线程按内容（魂印 id / 技能 id +
// 节点 + 施法方 + 时点）留一份模板节点，注册内容与模板逐字段一致时直接拷贝节点。
//
// 判定：一次未命中的注册至少比命中多两次堆分配（核本身 + 参数向量），另加首次入模板表
// 的一次。据此分三组，每组只盯一处注册：
//   S 魂印节点注册：在新建的真实上下文上直接调 SoulMark::register_soul_effect（登场与
//     更新器桶重注册走的是同一个入口），每次调用换一个新上下文——首次调用模板为空，
//     之后各次命中。
//   O 选择期注册：同样在新建的真实上下文上直接调 Skills::on_selected，每次换新上下文。
//   B 出手后分支注册：register_branch 是私有入口、只能经真实对局走到，所以用整局对比——
//     每套双方各 3 个不同真实技能各用一次；预热局把双方阵容对调（模板按施法方区分，
//     对调后正式安排下的模板仍是冷的，而各技能首次执行带来的首次分配已被预热消化）。
//   每组：热轮 == 热轮 2（可复现），冷轮 − 热轮 ≥ 下界（下界 = 该组节点数 × 2）。
// 摘除核复用后冷热两次调用分配完全相同（差值 0），对应的那组转红；其余组不受影响
// （分点变异见提交说明）。
// 本探针只在**不带 trace** 的套件里运行：D16 trace 自身会引入无关分配（同
// scenario_clone_materialize_move 的约定），带 trace 的 golden 轮次保持休眠。
// 口径依据：include/effects/continuousEffect.h（核不可变、按引用计数共享）、
// src/entities/soul_mark_manager.cpp register_soul_effect、src/entities/skills.cpp
// on_selected / register_branch（每个技能都带一条 effect_apply_base_priority 选择期节点）。
#include <entities/pet_factory.h>
#include <entities/soul_mark_manager.h>
#include <plugin/plugin_interface.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <functional>
#include <new>
#include <utility>
#include <vector>

#include "scenario_harness.h"

namespace allocation_probe {
thread_local bool enabled = false;
thread_local std::size_t count = 0;
void record() noexcept {
    if (enabled) ++count;
}
}

// Test-executable-only interception: no production hooks or hot-path branches.
void* operator new(std::size_t size) {
    if (void* ptr = std::malloc(size ? size : 1)) {
        allocation_probe::record();
        return ptr;
    }
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete[](void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete[](void* ptr, std::size_t) noexcept { std::free(ptr); }

namespace {

// 测试魂印 id 段（避开真实魂印号段；同 scenario_019 的避让约定）。
constexpr int kMarkPermanent = 99071;
constexpr int kSoulNodes = 3;
constexpr std::array<int, 5> kPlainSkills{10001, 10001, 10001, 10001, 10001};   // 撞击
// 选择期夹具用 28319 大雪纷飞（条件先制）：基值先制之外还有条件先制选择期节点。
constexpr int kSelectionSkill = 28319;
// B 组：2 套 × 双方各 3 个互不相同的真实技能（含带效果与不带效果的）。
constexpr int kSkillFixtures = 2;
constexpr int kSkillIds[3 * 2 * kSkillFixtures] = {10038, 10057, 20017, 20010, 28319, 10008,
                                                   10024, 10354, 10009, 10033, 10088, 10297};
constexpr int kRounds = 3;

int g_node_fires = 0;
EffectResult count_node(BattleContext*, const EffectArgs& args) {
    if (args.int_args && args.int_count >= 1) ++g_node_fires;
    return EffectResult::kOk;
}

ElfPet plain_pet(const char* name, int id, int speed) {
    return scenario::make_pet(id, name, kPlainSkills, speed, /*atk=*/20, /*hp=*/20000);
}

// 新建一个走到"等输入"的真实上下文，只统计 call 这次调用的堆分配。
// 夹具由 call 自己准备（定义、技能对象都在计量窗口之外）。
template <class Prepare>
std::size_t allocations_of(Prepare prepare, const std::function<void(BattleContext&, ElfPet&)>& call) {
    const auto pet_a = prepare();
    scenario::ScenarioBattle battle(scenario::make_party(pet_a),
                                    scenario::make_party(plain_pet("乙方", 1, 90)));
    battle.start();
    allocation_probe::count = 0;
    allocation_probe::enabled = true;
    call(battle.ctx(), battle.pet(0));
    allocation_probe::enabled = false;
    return allocation_probe::count;
}

// 基线夹具：双方都是撞击。
ElfPet plain_fixture() { return plain_pet("甲方", 0, 100); }

struct ColdWarm {
    std::size_t cold = 0;
    std::size_t warm = 0;
    std::size_t warm2 = 0;
};

template <class Call>
ColdWarm three_calls(Call call) {
    ColdWarm result;
    result.cold = allocations_of(plain_fixture, call);
    result.warm = allocations_of(plain_fixture, call);
    result.warm2 = allocations_of(plain_fixture, call);
    return result;
}

void check(const char* label, const ColdWarm& result, std::size_t nodes) {
    std::fprintf(stderr, "  [%s] allocations cold=%zu warm=%zu warm2=%zu saved=%zu (bound %zu)\n",
                 label, result.cold, result.warm, result.warm2, result.cold - result.warm, nodes * 2);
    CHECK_EQ(result.warm2, result.warm, "命中的两次调用分配数可复现");
    CHECK(result.cold >= result.warm + nodes * 2, "未命中比命中至少多出 节点数 × 2 次分配");
}

// ── B 组：整局对比 ───────────────────────────────────────────────────────
using Action = std::pair<BattleFsm::ActionType, int>;
using Party = std::array<ElfPet, 6>;

constexpr std::array<Action, kRounds> kAllOut{
    Action{BattleFsm::ActionType::SELECT_SKILL, 0}, Action{BattleFsm::ActionType::SELECT_SKILL, 1},
    Action{BattleFsm::ActionType::SELECT_SKILL, 2}};

struct Fixture {
    Party party_a;
    Party party_b;
    std::array<Action, kRounds> script_a;
    std::array<Action, kRounds> script_b;
};

ElfPet skilled_pet(const char* name, int first_skill, int speed) {
    return scenario::make_pet(12, name,
                              {kSkillIds[static_cast<std::size_t>(first_skill)],
                               kSkillIds[static_cast<std::size_t>(first_skill + 1)],
                               kSkillIds[static_cast<std::size_t>(first_skill + 2)], 10001, 10001},
                              speed, /*atk=*/20, /*hp=*/20000);
}

Fixture skill_fixture(int index) {
    return Fixture{scenario::make_party(skilled_pet("甲方", 6 * index, 100)),
                   scenario::make_party(skilled_pet("乙方", 6 * index + 3, 90)), kAllOut, kAllOut};
}

Fixture swapped(const Fixture& fixture) {
    return Fixture{fixture.party_b, fixture.party_a, fixture.script_b, fixture.script_a};
}

struct Outcome {
    std::size_t allocations = 0;
    int rounds = 0;
    std::array<int, 2> hp{};
};

// 跑满 kRounds 回合；只统计回合内的堆分配（开局装配不计）。
Outcome play(const Fixture& fixture) {
    scenario::ScenarioBattle battle(fixture.party_a, fixture.party_b);
    battle.start();
    Outcome out;
    allocation_probe::count = 0;
    allocation_probe::enabled = true;
    for (int r = 0; r < kRounds; ++r) {
        battle.submit_operation(0, fixture.script_a[static_cast<std::size_t>(r)].first,
                                fixture.script_a[static_cast<std::size_t>(r)].second);
        battle.submit_operation(1, fixture.script_b[static_cast<std::size_t>(r)].first,
                                fixture.script_b[static_cast<std::size_t>(r)].second);
        battle.drive();
        ++out.rounds;
        if (battle.state() == State::FINISHED) break;
    }
    allocation_probe::enabled = false;
    out.allocations = allocation_probe::count;
    for (int side = 0; side < 2; ++side) out.hp[static_cast<std::size_t>(side)] = battle.pet(side).hp();
    return out;
}

struct Phase {
    std::size_t allocations = 0;
    std::vector<Outcome> outcomes;
};

Phase run_phase(const std::vector<Fixture>& fixtures) {
    Phase phase;
    for (const auto& fixture : fixtures) {
        phase.outcomes.push_back(play(fixture));
        phase.allocations += phase.outcomes.back().allocations;
    }
    return phase;
}

bool same_outcomes(const Phase& a, const Phase& b) {
    if (a.outcomes.size() != b.outcomes.size()) return false;
    for (std::size_t i = 0; i < a.outcomes.size(); ++i) {
        if (a.outcomes[i].rounds != b.outcomes[i].rounds || a.outcomes[i].hp != b.outcomes[i].hp) {
            return false;
        }
    }
    return true;
}

}  // namespace

int main() {
    if (std::getenv("SBS_SCENARIO_TRACE")) return 0;
    if (!PetFactory::initialize_runtime_data()) {
        std::cerr << "failed to init runtime data" << std::endl;
        return 1;
    }
    // 注册测试魂印程序（在构造 SoulMark 之前——SoulMark 构造时从 manager 取程序）。
    SoulMarkManager::getInstance().registerSoulMarkProgram(
        kMarkPermanent,
        {SoulMarkNodeRef(State::BATTLE_ROUND_START, &count_node),
         SoulMarkNodeRef(State::BATTLE_ROUND_START, &count_node),
         SoulMarkNodeRef(State::BATTLE_ROUND_START, &count_node)});
    SoulMark mark(kMarkPermanent, "常驻魂印", "");   // 3 个常驻节点（duration_rounds=0）

    // ── S：魂印节点注册（登场注册与更新器桶重注册的同一入口）──
    check("soul", three_calls([&mark](BattleContext& ctx, ElfPet&) {
              mark.register_soul_effect(&ctx, /*owner=*/0, /*owner_on_stage=*/true, /*host_slot=*/0);
          }),
          static_cast<std::size_t>(kSoulNodes));

    // ── O：选择期注册。夹具精灵 0 号槽是大雪纷飞（28319：基值先制 + 条件先制两条
    //    选择期节点）；技能对象属于上下文里的精灵，在计量窗口之外构造。──
    ColdWarm selection;
    {
        const auto prepare = [] {
            return scenario::make_pet(0, "甲方", {kSelectionSkill, 10001, 10001, 10001, 10001},
                                      /*speed=*/100, /*atk=*/20, /*hp=*/20000);
        };
        const auto call = [](BattleContext& ctx, ElfPet& pet) { pet.skills[0].on_selected(&ctx, /*owner=*/0); };
        selection.cold = allocations_of(prepare, call);
        selection.warm = allocations_of(prepare, call);
        selection.warm2 = allocations_of(prepare, call);
    }
    check("on_selected", selection, std::size_t{2});

    // ── B：出手后分支注册（整局对比）──
    std::vector<Fixture> fixtures;
    std::vector<Fixture> warmup;
    for (int i = 0; i < kSkillFixtures; ++i) {
        fixtures.push_back(skill_fixture(i));
        warmup.push_back(swapped(fixtures.back()));
    }
    (void)run_phase(warmup);
    const Phase cold = run_phase(fixtures);
    const Phase warm = run_phase(fixtures);
    const Phase warm2 = run_phase(fixtures);
    std::fprintf(stderr, "  [branch] allocations cold=%zu warm=%zu warm2=%zu saved=%zu (bound %zu)\n",
                 cold.allocations, warm.allocations, warm2.allocations,
                 cold.allocations - warm.allocations, static_cast<std::size_t>(kSkillFixtures * 6 * 2));
    CHECK(same_outcomes(cold, warm) && same_outcomes(warm, warm2), "三轮逐局终局一致（复用只省分配）");
    CHECK_EQ(warm2.allocations, warm.allocations, "热轮分配数逐轮可复现");
    CHECK(cold.allocations >= warm.allocations + static_cast<std::size_t>(kSkillFixtures * 6 * 2),
          "冷轮比热轮至少多出 首次使用的技能数 × 2 次分配");
    for (const auto& fixture : fixtures) {
        CHECK_EQ(play(fixture).rounds, kRounds, "技能夹具跑满回合");
    }

    std::cout << "scenario_effect_core_reuse_alloc PASS" << std::endl;
    return 0;
}
