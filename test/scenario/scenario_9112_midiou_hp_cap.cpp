// J340：米蒂欧山峦破碎（35063）的 841。两侧各自按原上限削减 1/{0}，
// 余量向上取整，钳当前体力但不当伤害处理。依据 effect_info[841]、削上限原语，
// 同载体图鉴：https://news.4399.com/gonglue/seer/tujian/938591.htm

#include <algorithm>
#include <array>
#include <tuple>
#include <vector>

#include <entities/pet_factory.h>
#include <fsm/local_battle_control.h>

#include "scenario_harness.h"

namespace {

using scenario::make_party;
using scenario::make_pet;
using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;

constexpr int kCap = 841;
constexpr int kMountain = 35063;
constexpr int kCoLoss = 28221;
constexpr int kAnyHit = 10001;

ElfPet pet(int id, int skill, int speed, int hp) {
    auto p = make_pet(id, "削上限场景", {skill, kAnyHit, kAnyHit, kAnyHit, kAnyHit}, speed, 1, hp);
    p.skills[0].must_hit = true;
    scenario::set_crit_sixteenths(p, 0);
    return p;
}

int max_hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].numericalBase[NumericalPropertyIndex::HP];
}

void check_slices() {
    const std::array<std::pair<int, int>, 4> carriers{{{24505, 4}, {kCoLoss, 3},
                                                     {34783, 4}, {kMountain, 4}}};
    for (const auto& [move, divisor] : carriers) {
        const Skills skill(move);
        const auto& records = skill.rawEffectRecords();
        const auto it = std::find_if(records.begin(), records.end(), [](const auto& record) {
            return record.effect_id == kCap;
        });
        REQUIRE(it != records.end());
        CHECK(it->args == std::vector<int>{divisor}, "841 读取真实载体的分母 " + std::to_string(move));
    }
}

void cast(ScenarioBattle& battle) {
    battle.submit_operation(0, Action::SELECT_SKILL, 0);
    battle.submit_operation(1, Action::NONE, 0);
    battle.drive();
}

void check_battle() {
    {
        ScenarioBattle battle(make_party(pet(4945, kMountain, 300, 901)),
                              make_party(pet(2, kAnyHit, 100, 1103)));
        battle.start();
        battle.pet(1).hp() = 411;
        battle.pet(1).shield_bank_.add(0, 1000, 48, 0);
        battle.pet(1).hood_bank_.add(0, 500, 48, 0);
        cast(battle);
        CHECK_EQ(max_hp(battle.ctx(), 0), 676, "山峦破碎削自身 901/4，当前体力只钳到新上限");
        CHECK_EQ(battle.pet(0).hp(), 676, "施放者原来满血，当前体力随上限下降");
        CHECK_EQ(max_hp(battle.ctx(), 1), 828, "对手按其自己的 1103/4 削上限，不按施放者体力");
        CHECK_EQ(battle.pet(1).hp(), 411, "低于新上限不另外扣血，红伤由护盾吸收");
        CHECK(battle.pet(1).shield_bank_.total() > 0 && battle.pet(1).shield_bank_.total() < 1000,
              "同技的普通红伤仍独立进入护盾");
        CHECK_EQ(battle.pet(1).hood_bank_.total(), 500, "削上限不是粉伤，不消耗护罩");
    }
    {
        ScenarioBattle battle(make_party(pet(4473, kCoLoss, 100, 1201)),
                              make_party(pet(2, kAnyHit, 300, 1000)));
        battle.start();
        cast(battle);
        CHECK_EQ(max_hp(battle.ctx(), 0), 801, "后手属性载体按完整三分之一削上限");
        CHECK_EQ(max_hp(battle.ctx(), 1), 667, "1000 的三分之一是 333 点，不是 33% 的 330 点");
    }
    {
        ScenarioBattle battle(make_party(pet(2940, 24505, 300, 1)),
                              make_party(pet(2, kAnyHit, 100, 1)));
        battle.start();
        cast(battle);
        for (int side : {0, 1}) {
            CHECK_EQ(max_hp(battle.ctx(), side), 1, "比例削减不把上限降到零");
            CHECK_EQ(battle.pet(side).hp(), 1, "属性载体不会把最低体力误算成击杀");
        }
    }
}

void check_clone() {
    LocalBattleControl battle;
    const auto root = battle.start({SeerRobot(make_party(pet(4945, kMountain, 300, 901))),
                                    SeerRobot(make_party(pet(2, kAnyHit, 100, 1103)))}, 9112u, 0, true);
    CHECK(root, root.error);
    const auto active = [&](LocalBattleControl::Id id) -> const BattleContext& {
        const auto* ctx = battle.context(id);
        REQUIRE(ctx != nullptr);
        CHECK(ctx->need_input() && ctx->currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT,
              "处于可继续选技的决策点");
        return *ctx;
    };
    const auto play = [&](LocalBattleControl::Id id) {
        auto result = battle.submit(id, 0, BattleCloneAction::SelectSkill, 0);
        CHECK(result.primary.ok, result.primary.error);
        result = battle.submit(id, 1, BattleCloneAction::Skip);
        CHECK(result.primary.ok, result.primary.error);
    };
    const auto state = [](const BattleContext& ctx) {
        const auto& p0 = ctx.seerRobot[0].elfPets[ctx.on_stage[0]];
        const auto& p1 = ctx.seerRobot[1].elfPets[ctx.on_stage[1]];
        return std::tuple{ctx.roundCount, p0.hp(), p1.hp(), max_hp(ctx, 0), max_hp(ctx, 1),
                          p0.skills[0].pp, ctx.rng().state()};
    };
    play(root.id);
    CHECK_EQ(max_hp(active(root.id), 0), 676, "克隆前真实施放已经改变上限");
    CHECK_EQ(max_hp(active(root.id), 1), 828, "未克隆的目标也已改变上限");
    auto clone = battle.clone(root.id);
    CHECK(clone, clone.error);
    CHECK(state(active(clone.id)) == state(active(root.id)), "克隆保存两侧体力上限和随机状态");
    for (const auto [own, foe] : {std::pair{507, 621}, std::pair{381, 466}}) {
        const auto before = state(active(root.id));
        play(clone.id);
        CHECK(state(active(root.id)) == before, "分支先施放不污染母局");
        CHECK_EQ(max_hp(active(clone.id), 0), own, "分支按当前自身上限继续削减");
        CHECK_EQ(max_hp(active(clone.id), 1), foe, "分支按当前对手上限继续削减");
        play(root.id);
        CHECK(state(active(clone.id)) == state(active(root.id)), "同样操作得到一致的体力、上限、PP 和 RNG");
    }
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    check_slices();
    check_battle();
    check_clone();
}
