#include <utils/sbs_rand.h>
// 场景 4960 —— K340 双概率异常+异常门威力族（709，soul_lib/k340_dual_prob_anomaly_power.cpp）
//（2026-10-21，worktree ../agents/k340；号段 4960-4969）
//
// 断言口径（拍打 atk=300 → 红伤 [87,102]，威力 ×2 → [174,204]；对手 NONE）：
//   - T4960 实参统计：30 刀烧伤回合 ∈ [6,24]（p=0.5）、麻痹回合 ≥1（p=0.3，
//     P(零)≈0.002%）。
//   - T4961 双 100% 档：本刀即双异常 → 威力门开 → 掉血 ∈ [174,204]。
//   - T4962 双 0% 关闸：无异常 → 只红伤 [87,102]。
//   - T4963 boss 无效：100% 档 → 无异常、只红伤。
//   - T4964 同概率双掷点身份、门控及旧版逐种子 RNG 对照。
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

#include <entities/pet_factory.h>
#include <fsm/battleContext.h>
#include <fsm/battleFsm.h>
#include <primitives/battle_primitives.h>

#include "chance_probe_mode.h"
#include "scenario_harness.h"

using namespace scenario;

namespace {

constexpr int kPaiDa = 10004;
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kParalysis = static_cast<int>(AbnormalStatusId::Paralysis);
constexpr int kMaxHp = 800000;

SoulMark make_mark(std::vector<int> row) {
    // DB args 原序直注（宿主 owned_int_args 通道）。
    SoulMark sm(709, "K340 魂印", "test", EffectArgs(std::move(row)));
    sm.monster_id = 3012;
    return sm;
}

ElfPet mark_pet(std::vector<int> row) {
    ElfPet p = make_pet(1, "狂刃血鬼", {kPaiDa, kPaiDa, kPaiDa, kPaiDa, kPaiDa},
                        /*speed=*/300, /*atk=*/300, kMaxHp, make_mark(std::move(row)));
    for (Skills& s : p.skills) {
        s.must_hit = 0;
        s.accuracy = 100;
    }
    return p;
}

ElfPet foe_pet() {
    ElfPet p = make_pet(2, "对手", {kPaiDa, kPaiDa, kPaiDa, kPaiDa, kPaiDa},
                        /*speed=*/100, /*atk=*/1, kMaxHp);
    for (Skills& s : p.skills) {
        s.must_hit = 0;
        s.accuracy = 100;
    }
    return p;
}

int mark_attack_round(ScenarioBattle& b) {
    BattleContext& ctx = b.ctx();
    const int foe0 = ctx.getPet(1).hp();
    b.submit_operation(0, BattleFsm::ActionType::SELECT_SKILL, 0);
    b.submit_operation(1, BattleFsm::ActionType::NONE, -1);
    b.drive();
    return foe0 - ctx.getPet(1).hp();
}

struct SoulSamples final : ChanceResolver {
    std::vector<ChancePick> picks;

    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        throw std::logic_error("sample-only resolver must not force a roll");
    }
    void record_sample(const ChancePoint& point, int outcome) override {
        if (point.kind == ChanceSiteKind::SoulMark) {
            picks.push_back({point, outcome});
        }
    }
};

struct ChanceProbe {
    std::vector<ChancePick> picks;
    SbsRng rng;
};

constexpr int kTraceOwner = 1;   // Reverse the existing fixture's sides to exercise attribution.
constexpr int kTraceFoe = 0;

ChanceProbe probe_chance(unsigned seed, int burn_pct, int para_pct,
                         bool boss = false, bool attribute = false) {
    // Invalid codes isolate the two legacy rolls: validation is after the roll, but no
    // anomaly application or duration draw can intervene. Zero percentages give the baseline.
    constexpr int kInvalidStatus = 999;
    auto owner = mark_pet({1, burn_pct, kInvalidStatus, para_pct, kInvalidStatus, 1, 2});
    owner.skills[0].must_hit = true;
    if (attribute) {
        owner.skills[0].type = SkillType::Attribute;
    }
    SoulSamples trace;
    ScenarioBattle b(make_party(foe_pet()), make_party(owner));
    auto& ctx = b.ctx();
    ctx.seed_rng(seed);
    ctx.is_boss_challenge = boss;
    b.start();
    ctx.binary_chance_replay.emplace().weighted_resolver = &trace;
    ctx.debug_step_mode = true;
    b.submit_operation(kTraceFoe, BattleFsm::ActionType::NONE, -1);
    b.submit_operation(kTraceOwner, BattleFsm::ActionType::SELECT_SKILL, 0);
    ctx.debug_step_mode = false;
    // This step issues and drains EVENT_SKILL_USED, without going on to attack damage.
    b.step_until(State::BATTLE_FIRST_ON_SKILL_HIT);
    CHECK(b.state() == State::BATTLE_FIRST_ON_SKILL_HIT, "fixture reaches skill execution");
    const auto before = ctx.skill_use_seq[kTraceOwner];
    b.step();
    CHECK_EQ(ctx.skill_use_seq[kTraceOwner], before + 1, "owner actually used the skill");
    CHECK(!ctx.has_any_active_abnormal_status(kTraceFoe), "invalid codes never apply an anomaly");
    ctx.binary_chance_replay.reset();
    return {std::move(trace.picks), ctx.rng()};
}

void check_native_chance() {
    const std::vector<ChanceOption> weights{{1, 50}, {0, 50}};
    for (unsigned seed : {1u, 2u, 42u, 739806647u}) {
        const auto disabled = probe_chance(seed, 0, 0);
        CHECK(disabled.picks.empty(), "0% skips both sites");
        const auto both = probe_chance(seed, 50, 50);
        CHECK_EQ(both.picks.size(), 2u, "709 must trace both rolls even with invalid status codes");
        auto legacy = disabled.rng;
        for (int subsite : {0, 1}) {
            const auto& pick = both.picks[subsite];
            CHECK_EQ(pick.point.rule_id, 709, "roll is attributed to the registered mark");
            CHECK_EQ(pick.point.subsite_id, subsite, "burn (0) precedes paralysis (1)");
            CHECK_EQ(pick.point.actor, kTraceOwner, "the mark holder is the actor");
            CHECK_EQ(pick.point.target, kTraceFoe, "the foe is the anomaly recipient");
            CHECK(pick.point.draw == ChanceDraw::LegacyModulo && pick.point.options == weights,
                  "both sites use the old modulo mapping with success first");
            const bool expected = legacy.next() % 100 < 50;
            CHECK_EQ(pick.outcome, expected, "matches the old roll at seed " << seed);
        }
        CHECK_EQ(both.rng.state(), legacy.state(), "exactly two legacy draws");

        const auto para_only = probe_chance(seed, 0, 50);
        CHECK_EQ(para_only.picks.size(), 1u, "disabling burn leaves one roll");
        CHECK(para_only.picks[0].point == both.picks[1].point,
              "paralysis retains its identity when the preceding site is disabled");
        legacy = disabled.rng;
        const bool expected = legacy.next() % 100 < 50;
        CHECK_EQ(para_only.picks[0].outcome, expected, "paralysis takes the first ticket when burn is disabled");
        CHECK_EQ(para_only.rng.state(), legacy.state(), "exactly one legacy draw");
    }

    const auto guaranteed = probe_chance(42, 100, 100);
    CHECK(guaranteed.picks.empty(), "100% endpoints never open a chance branch");
    CHECK_EQ(guaranteed.rng.state(), probe_chance(42, 0, 0).rng.state(), "100% endpoints consume no RNG");
    for (bool boss : {false, true}) {
        const bool attribute = !boss;
        const auto gated = probe_chance(42, 50, 50, boss, attribute);
        CHECK(gated.picks.empty(), "boss and attribute gates both skip the rolls");
        CHECK_EQ(gated.rng.state(), probe_chance(42, 0, 0, boss, attribute).rng.state(),
                 "the gates leave the RNG unchanged relative to 0%");
    }
}

}  // namespace

int main() {
    if (!PetFactory::initialize_runtime_data()) {
        std::cerr << "failed to init runtime data" << std::endl;
        return 1;
    }

    // ══ T4960 实参统计：烧伤带 / 麻痹至少一次 ══════════════════════════════════
    {
        sbs_srand(4960);
        ScenarioBattle b(make_party(mark_pet({1, 50, 2, 30, 0, 1, 2})),
                         make_party(foe_pet()));
        b.start();
        BattleContext& ctx = b.ctx();
        int burn_rounds = 0;
        int para_rounds = 0;
        for (int i = 0; i < 30; ++i) {
            mark_attack_round(b);
            if (ctx.has_active_abnormal_status(1, kBurn)) {
                ++burn_rounds;
            }
            if (ctx.has_active_abnormal_status(1, kParalysis)) {
                ++para_rounds;
            }
        }
        CHECK(burn_rounds >= 6 && burn_rounds <= 24,
              "T4960 709：30 刀 50% 烧伤回合 ∈ [6,24]（实测 " +
                  std::to_string(burn_rounds) + "）");
        CHECK(para_rounds >= 1,
              "T4960 709：30 刀 30% 麻痹至少一次（实测 " +
                  std::to_string(para_rounds) + "）");
        std::cout << "  [T4960] 双概率统计 通过（烧伤 " << burn_rounds << " / 麻痹 "
                  << para_rounds << "）\n";
    }

    // ══ T4961 双 100% 档（仅麻痹带伤害面）：异常落 → 威力门开 ×2 ════════════════
    //（⚠️ 实证：烧伤施加自带 ~max/8 即时伤害（100103）污染掉血断言——威力门改用
    //  仅麻痹 100% 档（麻痹无伤害面），drop = 红伤×2 纯净。）
    {
        sbs_srand(4961);
        ScenarioBattle b(make_party(mark_pet({1, 0, 2, 100, 0, 1, 2})),
                         make_party(foe_pet()));
        b.start();
        const int drop = mark_attack_round(b);
        CHECK(drop >= 172 && drop <= 206,
              "T4961 709：异常落（麻痹）→ 威力 ×2 ∈ [172,206]（实测 " +
                  std::to_string(drop) + "）");
        std::cout << "  [T4961] 异常门威力 ×2 通过\n";
    }

    // ══ T4962 双 0% 关闸：只红伤 ═══════════════════════════════════════════════
    {
        sbs_srand(4962);
        ScenarioBattle b(make_party(mark_pet({1, 0, 2, 0, 0, 1, 2})),
                         make_party(foe_pet()));
        b.start();
        const int drop = mark_attack_round(b);
        CHECK(drop >= 87 && drop <= 102,
              "T4962 709：双 0% 关闸 → 只红伤 [87,102]（实测 " +
                  std::to_string(drop) + "）");
        std::cout << "  [T4962] 关闸对照 通过\n";
    }

    // ══ T4963 boss 无效：100% 档不施加不翻倍 ═══════════════════════════════════
    {
        sbs_srand(4963);
        ScenarioBattle b(make_party(mark_pet({1, 100, 2, 100, 0, 1, 2})),
                         make_party(foe_pet()));
        b.ctx().is_boss_challenge = true;
        b.start();
        BattleContext& ctx = b.ctx();
        const int drop = mark_attack_round(b);
        CHECK(!ctx.has_active_abnormal_status(1, kBurn) &&
                  !ctx.has_active_abnormal_status(1, kParalysis),
              "T4963 709：boss 无效 → 不施加");
        CHECK(drop >= 87 && drop <= 102,
              "T4963 709：boss 无效 → 只红伤 [87,102]（实测 " +
                  std::to_string(drop) + "）");
        std::cout << "  [T4963] boss 无效门 通过\n";
    }

    if (scenario::run_chance_probes()) check_native_chance();  // T4964
    std::cout << "scenario_4960 PASS (K340 双概率异常+异常门威力族)" << std::endl;
    return 0;
}
