// R10：煌怒·天煞真实魂印 390 的 STAGE 节点；对照 DB effect_icon 169、场景 3295。
// 数据来源：https://github.com/SeerAPI/seer-unity-assets

#include <array>
#include <tuple>

#include <entities/pet_factory.h>
#include <fsm/local_battle_control.h>

#include "scenario_harness.h"

namespace {

constexpr int kTiansha = 2815;
constexpr int kBarus = 6;
constexpr int kMark = 390;
constexpr State kRoundStart = State::BATTLE_ROUND_START;
constexpr State kRefresh = State::BATTLE_ROUND_COMPLETION;
using Action = BattleCloneAction;
using Id = LocalBattleControl::Id;

ElfPet load(int id, std::array<int, 5> skills) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = skills;
    request.numerical_base = {1200, 1200, 1200, 1200, 1200, 9000};
    return PetFactory::create_pet(request);
}

const ContinuousEffect& stage_node(const BattleContext& ctx) {
    const auto& entries = ctx.soul_mark_effects.at(kRoundStart, 0);
    REQUIRE(entries.size() == 1);
    return entries.begin()->second;
}

void turn(LocalBattleControl& battle, Id id, Action own = Action::SelectSkill, int slot = 0,
          Action foe = Action::SelectSkill) {
    auto result = battle.submit(id, 0, own, slot);
    REQUIRE(result.primary.ok);
    result = battle.submit(id, 1, foe, 0);
    CHECK(result.primary.ok, result.primary.error);
}

void check_clone(const std::array<ElfPet, 6>& own, const std::array<ElfPet, 6>& foe) {
    LocalBattleControl battle;
    auto start = [&] { return battle.start({SeerRobot(own), SeerRobot(foe)}, 9116u, 0, true); };
    const auto root = start();
    CHECK(root, root.error);
    const auto state = [&](Id id) {
        const auto* ctx = battle.context(id);
        REQUIRE(ctx != nullptr);
        CHECK(ctx->need_input() && ctx->currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT,
              "真正等待选择操作");
        const auto& self = ctx->seerRobot[0].elfPets[ctx->on_stage[0]];
        const auto& enemy = ctx->seerRobot[1].elfPets[ctx->on_stage[1]];
        return std::tuple{ctx->on_stage[0], ctx->ability_levels[0][1], ctx->ability_levels[0][4],
                          self.hp(), enemy.hp(), self.skills[0].pp, enemy.skills[0].pp,
                          ctx->roundCount, ctx->rng().state()};
    };
    const auto initial = state(root.id);
    const auto& original_stage = stage_node(*battle.context(root.id));
    const int initial_round = original_stage.getRegisteredRound();
    const int initial_epoch = original_stage.valid_id_;
    const auto branch = battle.clone(root.id);
    CHECK(branch, branch.error);
    CHECK(state(branch.id) == initial, "首次选择点克隆保留真实状态");
    const auto& copied_stage = stage_node(*battle.context(branch.id));
    CHECK_EQ(copied_stage.getRegisteredRound(), initial_round, "未重跑登场注册");
    CHECK_EQ(copied_stage.valid_id_, initial_epoch, "保持效果 epoch");
    REQUIRE(battle.context(branch.id)->updater_effects.at(kRefresh, 0).size() == 1);

    for (int round = 1; round <= 2; ++round) {
        const auto before = state(root.id);
        turn(battle, branch.id);
        CHECK(state(root.id) == before, "只推进子局不污染母局");
        CHECK_EQ(std::get<1>(state(branch.id)), round, "真实 390 每回合特攻 +1");
        CHECK_EQ(std::get<2>(state(branch.id)), round, "真实 390 每回合速度 +1");
        CHECK(stage_node(*battle.context(branch.id)).getRegisteredRound() > initial_round,
              "复制的刷新器更新注册回合，不是依赖旧常驻节点");
        turn(battle, root.id);
        CHECK(state(branch.id) == state(root.id), "同输入逐回合得到相同体力、PP、等级和 RNG");
    }
    CHECK(std::get<8>(state(root.id)) != std::get<8>(initial), "真实攻击推进 RNG");
    const auto independent = start();
    CHECK(independent, independent.error);
    CHECK(state(independent.id) == initial, "独立新局不读旧局的魂印、PP 或 RNG 状态");

    const auto before_switch = state(root.id);
    turn(battle, branch.id, Action::ChoosePet, 1, Action::Skip);
    CHECK_EQ(std::get<0>(state(branch.id)), 1, "子局切出天煞");
    CHECK_EQ(std::get<1>(state(branch.id)), 0, "场下魂印不强化替补");
    CHECK(state(root.id) == before_switch, "切换与更新器也按局隔离");
    const auto parked = battle.clone(branch.id);
    CHECK(parked, parked.error);
    CHECK(battle.close(root.id), "关闭母局");
    CHECK(battle.close(branch.id), "关闭此分支的直接来源");
    turn(battle, parked.id, Action::ChoosePet, 0, Action::Skip);
    CHECK_EQ(std::get<0>(state(parked.id)), 0, "从停泊状态正常换回天煞");
    CHECK_EQ(std::get<1>(state(parked.id)), 1, "无原局引用，回场照常注册并执行魂印");
    CHECK_EQ(std::get<2>(state(parked.id)), 1, "回场不是复用旧等级");
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto tiansha = load(kTiansha, {10001, 10467, 10538, 20168, 21528});
    const auto barus = load(kBarus, {10004, 10018, 10024, 10027, 10046});
    const auto empty = PetFactory::create_empty_pet();
    CHECK_EQ(tiansha.soulMark.id, kMark, "真实 DB 默认装配 390");
    CHECK_EQ(tiansha.soulMark.monster_id, kTiansha, "真实宿主身份");
    const std::array own{tiansha, barus, empty, empty, empty, empty};
    const std::array foe{barus, empty, empty, empty, empty, empty};
    {
        scenario::ScenarioBattle b(own, foe);
        b.start();
        b.submit_operation(0, BattleFsm::ActionType::NONE, 0);
        b.submit_operation(1, BattleFsm::ActionType::NONE, 0);
        CHECK_EQ(b.ctx().ability_levels[0][1], 1, "原始整宠特攻行为不改");
        CHECK_EQ(b.ctx().ability_levels[0][4], 1, "原始整宠速度行为不改");
    }
    check_clone(own, foe);
}
