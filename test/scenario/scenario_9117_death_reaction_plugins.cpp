// R12：同一 FSM 时点、同一击败成因，对照 Normal 与 CleanupOnly。
// 沿用 021（薇尔诗 2513 场域 / 星皇 903 回血）和 8033（神谕沧岚 2343 水泪亡语）口径。
// DB effect_icon 2098 / 622 / 1932：https://github.com/SeerAPI/seer-unity-assets
// 2513 在替补入场前关闭；另一方仍有存活宿主时不关闭。2343 仅在普通击败时清水泪。
#include <array>

#include <entities/pet_factory.h>
#include <primitives/battle_primitives.h>

#include "../../resources/nutao_runtime.h"
#include "scenario_harness.h"

namespace {

using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;
using Policy = DefeatReactionPolicy;
constexpr int kBaseHp = 8000;
constexpr int kHurtHp = 5000;
constexpr int kVeersMark = 2513;
constexpr int kStarMark = 903;
constexpr int kCanglanMark = 2343;

ElfPet load_pet(int id, std::array<int, 5> skills, int speed, int max_hp = kBaseHp,
                bool oracle_on = false) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = skills;
    request.numerical_base = {100, 100, 1200, 1200, speed, max_hp};
    request.oracle_on = oracle_on;
    return PetFactory::create_pet(request);
}

void turn(ScenarioBattle& battle, int actor, int skill_slot) {
    for (int side = 0; side < 2; ++side) {
        battle.submit_operation(side, side == actor ? Action::SELECT_SKILL : Action::NONE,
                                side == actor ? skill_slot : -1);
    }
    CHECK_EQ(battle.state(), State::OPERATION_CHOOSE_SKILL_MEDICAMENT, "回合结束，回到操作输入");
}

void defeat_in_fsm(ScenarioBattle& battle, int side, Policy policy) {
    auto& ctx = battle.ctx();
    // 两边空过，停在正常的第二次死亡检查前。只注入致命结果和策略；其余由 FSM
    // 推进并投递事件，且经过后续死亡对账；不直接调用插件或 drain。
    battle.submit_operation(0, Action::NONE, -1);
    ctx.debug_step_mode = true;
    battle.submit_operation(1, Action::NONE, -1);
    ctx.debug_step_mode = false;
    constexpr State kDeathCheck = State::BATTLE_SECOND_MOVER_DEATH;
    for (int i = 0; i < 64 && battle.state() != kDeathCheck && !ctx.need_input(); ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), kDeathCheck, "停在本轮死亡检查前注入致命结果");
    REQUIRE(ctx.getPet(side).hp() > 0);
    const int slot = ctx.on_stage[side];
    ctx.getPet(side).hp() = 0;
    CHECK_EQ(defeat_pet(&ctx, side, slot, 1 - side, DefeatCause::EFFECT, policy),
             DefeatResult::DEFEATED, "经真实击败原语裁定死亡");
    battle.drive();
    CHECK_EQ(battle.state(), State::CHOOSE_AFTER_DEATH, "两种策略均到达死亡补位");
    CHECK_EQ(ctx.on_stage[side], slot, "观察前未换宠");
    CHECK_EQ(ctx.getPet(side).hp(), 0, "死亡事实不受反应策略影响");
}

void replace_front(ScenarioBattle& battle, int side) {
    battle.submit_operation(side, Action::CHOOSE_PET, 1);
    CHECK_EQ(battle.ctx().on_stage[side], 1, "正常死亡补位");
    CHECK_EQ(battle.state(), State::OPERATION_CHOOSE_SKILL_MEDICAMENT, "补位后可继续行动");
}

void check_field(Policy policy, const ElfPet& viers, const ElfPet& star, const ElfPet& filler,
                 const ElfPet& empty, bool other_side_survives = false) {
    ScenarioBattle battle({filler, star, other_side_survives ? viers : empty, empty, empty, empty},
                          {viers, filler, empty, empty, empty, empty});
    auto& ctx = battle.ctx();
    ctx.seed_rng(9117);
    battle.start();
    CHECK(ctx.block_offstage_to_onstage, "真实 2513 开启双边场域");
    ctx.getPet(0).hp() = kHurtHp;
    turn(battle, 0, 1);  // 剑舞：行动但不伤人，便于只观察真实 903 的回血。
    CHECK_EQ(ctx.getPet(0).hp(), kHurtHp, "场下 903 回血被抑制");

    defeat_in_fsm(battle, 1, policy);
    CHECK_EQ(ctx.block_offstage_to_onstage, other_side_survives,
             "换宠前即清掉失去最后宿主的场域；对方场下仍有存活宿主则保留");
    replace_front(battle, 1);
    turn(battle, 0, 1);
    const int expected_heal = other_side_survives ? 0 : kBaseHp / 8;
    CHECK_EQ(ctx.getPet(0).hp(), kHurtHp + expected_heal, "下一次行动验证场下 903 是否恢复");
}

void check_water_marks(const BattleContext& ctx, int tears, int water, int lock) {
    const auto& marks = ctx.plugin_storage;
    CHECK_EQ(nutao_pub_get(marks, kNutaoPubTears), tears, "蚀砚之泪计数");
    CHECK_EQ(nutao_pub_get(marks, kNutaoPubWater), water, "永恒之水计数");
    CHECK_EQ(nutao_pub_get(marks, kNutaoPubWaterLock), lock, "永恒之水锁定计数");
}

void check_water_king(Policy policy, const ElfPet& canglan, const ElfPet& tank,
                      const ElfPet& filler, const ElfPet& empty) {
    ScenarioBattle battle({canglan, filler, empty, empty, empty, empty},
                          {tank, empty, empty, empty, empty, empty});
    auto& ctx = battle.ctx();
    ctx.seed_rng(9117);
    battle.start();
    CHECK_EQ(ctx.getPet(0).shield_bank_.total(), 400, "真实 2343 登场盾");
    // 八次有盾攻击自然积满并锁定水；只清盾、不写水泪状态，再真实攻击挂泪。
    for (int i = 0; i < 8; ++i) {
        turn(battle, 0, 0);
    }
    ctx.getPet(0).shield_bank_.consume(400);
    CHECK_EQ(ctx.getPet(0).shield_bank_.total(), 0, "清盾后才能真实挂泪");
    turn(battle, 0, 0);
    check_water_marks(ctx, 1, 8, 8);

    defeat_in_fsm(battle, 0, policy);
    const bool retained = policy == Policy::CleanupOnly;
    check_water_marks(ctx, retained ? 1 : 0, retained ? 8 : 0, retained ? 8 : 0);
    replace_front(battle, 0);
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto empty = PetFactory::create_empty_pet();
    const auto filler = load_pet(6, {10004, 20010, 10018, 10024, 10046}, 400);
    const auto tank = load_pet(6, {10004, 20010, 10018, 10024, 10046}, 200, 50000);
    const auto viers = load_pet(4000, {10047, 22660, 14897, 22661, 14935}, 200);
    const auto star = load_pet(3291, {10499, 20530, 10047, 10539, 11317}, 300);
    const auto canglan = load_pet(3740, {10535, 20155, 10070, 20660, 10319}, 400, kBaseHp,
                                  /*oracle_on=*/true);
    CHECK_EQ(viers.soulMark.id, kVeersMark, "DB 默认装配薇尔诗 2513");
    CHECK_EQ(star.soulMark.id, kStarMark, "DB 默认装配星皇 903");
    CHECK_EQ(canglan.soulMark.id, kCanglanMark, "DB 神谕装配沧岚 2343");

    for (Policy policy : {Policy::Normal, Policy::CleanupOnly}) {
        check_field(policy, viers, star, filler, empty);
        check_water_king(policy, canglan, tank, filler, empty);
    }
    check_field(Policy::CleanupOnly, viers, star, filler, empty, /*other_side_survives=*/true);
}
