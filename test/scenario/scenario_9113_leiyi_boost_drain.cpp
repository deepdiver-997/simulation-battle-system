// J341：2164，雷·极光千刃等的正等级总量 × 行参；任一方处于异常时只翻倍一次。
// 依据 effect_info[2164] 与固定吸取的通用双段口径；图鉴：https://news.4399.com/gonglue/seer/tujian/1004296.htm

#include <algorithm>
#include <array>
#include <tuple>
#include <vector>

#include <abnormal-system/abnormal-types.h>
#include <entities/pet_factory.h>
#include <fsm/local_battle_control.h>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::make_party;
using scenario::make_pet;
using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;

constexpr int kLei = 37906;
constexpr int kBoostDrain = 2164;
constexpr int kSwordDance = 20010;
constexpr int kPlain = 10001;
constexpr int kHp = 8000;
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);

ElfPet pet(int side, bool isolated = false) {
    auto p = make_pet(side == 0 ? 4765 : 2, "吸取场景",
                     {side == 0 ? kLei : kPlain, kSwordDance, kPlain, kPlain, kPlain},
                     side == 0 ? 300 : 100, 1, kHp);
    for (auto& skill : p.skills) {
        skill.must_hit = true;
        if (isolated && skill.id == kLei) {
            skill.with_forked_body([](SharedSkillBody& body) {
                for (auto& [branch, nodes] : body.effectBranches) {
                    std::erase_if(nodes, [](const SkillEffectNode& node) { return node.effect.id != kBoostDrain; });
                }
                body.selection_effects_.clear();
            });
        }
    }
    scenario::set_crit_sixteenths(p, 0);
    return p;
}

void check_slices() {
    const std::array<std::pair<int, int>, 3> rows{{{37290, 40}, {37717, 30}, {kLei, 20}}};
    for (const auto& [move, amount] : rows) {
        const Skills skill(move);
        const auto& records = skill.rawEffectRecords();
        const auto it = std::find_if(records.begin(), records.end(), [](const auto& record) {
            return record.effect_id == kBoostDrain;
        });
        REQUIRE(it != records.end());
        CHECK(it->args == std::vector<int>{amount}, "载体 " + std::to_string(move) + " 取到每级吸取量");
    }
}

void check_leech(bool boosts, bool self_anomaly, bool foe_anomaly, bool hood) {
    ScenarioBattle battle(make_party(pet(0)), make_party(pet(1)));
    auto& ctx = battle.ctx();
    ctx.enable_tape(true);
    battle.start();
    battle.pet(0).hp() = 5000;
    if (boosts) {
        (void)stat_change(&ctx, 0, 0, 2);
        (void)stat_change(&ctx, 0, 1, 3);
        (void)stat_change(&ctx, 0, 3, -2);
    }
    if (self_anomaly) {
        CHECK(apply_anomaly(&ctx, 0, kBurn, 2, 1) == ApplyAnomalyResult::SUCCESS, "自身异常前置");
    }
    if (foe_anomaly) {
        CHECK(apply_anomaly(&ctx, 1, kFear, 2, 0) == ApplyAnomalyResult::SUCCESS, "对手异常前置");
    }
    if (hood) {
        battle.pet(1).hood_bank_.add(0, 500, 48, 0);
    }
    battle.submit_operation(0, Action::SELECT_SKILL, 0);
    battle.submit_operation(1, Action::NONE, 0);
    battle.drive();

    int fixed = 0, restored = 0, red = 0;
    for (const auto& sample : ctx.tape_.samples()) {
        for (const auto& event : sample.events) {
            if (event.type == EventType::EVENT_HEAL_RESTORED && event.target == 0) {
                restored += event.amount;
            } else if (event.type == EventType::EVENT_TAKE_DAMAGE && event.actor == 0 && event.target == 1) {
                if (event.damage_kind == static_cast<int>(DamageKind::FIXED)) {
                    fixed += event.amount;
                } else if (event.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                    red += event.amount;
                }
            }
        }
    }
    const int expected = boosts ? (self_anomaly || foe_anomaly ? 200 : 100) : 0;
    CHECK(red > 0, "完整原装攻击载体的红伤仍正常落地");
    CHECK_EQ(fixed, hood ? 0 : expected, "固定段按正等级求和、按双侧异常单次翻倍");
    CHECK_EQ(restored, expected, "吸取走同额恢复，护罩仅影响固定伤害段");
    if (hood) {
        CHECK_EQ(battle.pet(1).hood_bank_.total(), 500 - expected, "护罩实际挡住固定伤害段");
    }
}

void check_clone() {
    auto lead = pet(0, true);
    lead.hp() = 5000;
    LocalBattleControl battle;
    const auto root = battle.start({SeerRobot(make_party(lead)), SeerRobot(make_party(pet(1)))}, 9113u, 0, true);
    CHECK(root, root.error);
    const auto play = [&](LocalBattleControl::Id id, int move) {
        auto result = battle.submit(id, 0, BattleCloneAction::SelectSkill, move);
        CHECK(result.primary.ok, result.primary.error);
        result = battle.submit(id, 1, BattleCloneAction::Skip);
        CHECK(result.primary.ok, result.primary.error);
    };
    const auto state = [&](LocalBattleControl::Id id) {
        const auto* ctx = battle.context(id);
        REQUIRE(ctx != nullptr);
        CHECK(ctx->need_input() && ctx->currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT,
              "真实 FSM 等待下一轮决策");
        const auto& own = ctx->seerRobot[0].elfPets[ctx->on_stage[0]];
        const auto& foe = ctx->seerRobot[1].elfPets[ctx->on_stage[1]];
        return std::tuple{own.hp(), foe.hp(), ctx->ability_levels[0][0], ctx->roundCount,
                          own.skills[0].pp, ctx->rng().state()};
    };
    play(root.id, 1);  // 实战用剑舞给攻击 +2，再从下一轮决策克隆。
    const auto before = state(root.id);
    CHECK_EQ(std::get<2>(before), 2, "克隆前真实剑舞得到两级强化");
    const auto fork = battle.clone(root.id);
    CHECK(fork, fork.error);
    CHECK(state(fork.id) == before, "副本保留当前强化、体力、PP 和 RNG");
    for (int round = 1; round <= 3; ++round) {
        const auto parent = state(root.id);
        play(fork.id, 0);
        CHECK(state(root.id) == parent, "推进副本不会污染母局");
        CHECK_EQ(std::get<0>(state(fork.id)), std::get<0>(before) + 40 * round,
                 "分支每次实际按两级强化恢复 40 而非空对空");
        play(root.id, 0);
        CHECK(state(fork.id) == state(root.id), "同样动作逐轮一致");
    }
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    check_slices();
    check_leech(false, false, false, false);
    check_leech(true, false, false, false);
    check_leech(true, true, false, false);
    check_leech(true, false, true, false);
    check_leech(true, true, true, false);
    check_leech(true, false, false, true);
    check_clone();
}
