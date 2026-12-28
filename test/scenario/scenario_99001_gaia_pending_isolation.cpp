// 盖亚 2292：CAP→BLOCK 临时快照的分支隔离。
// 真实 FSM 用 29045 武装观察者；随后分阶段执行同一组回调，模拟未来克隆后的
// 回调副本共享代码、精灵状态按值复制。交错执行两条分支，检查账本和清理。
// BattleContext / DamagePipeline 当前不可复制，故此测试不是完整对局克隆。
#include <entities/pet_factory.h>
#include <fsm/battleFsm.h>
#include "scenario_harness.h"
#include "../../resources/gaia_wudao_runtime.h"

using namespace scenario;

int main() {
    CHECK(PetFactory::initialize_runtime_data(), "初始化技能数据");
    auto pet = make_pet(1, "盖亚", {29045, 10004, 10004, 10004, 10004}, 300, 1, 99999);
    auto foe = make_pet(2, "对手", {10004, 10004, 10004, 10004, 10004}, 100, 1, 99999);
    ScenarioBattle a(make_party(pet), make_party(foe));
    ScenarioBattle b(make_party(pet), make_party(foe));
    a.start();
    b.start();
    a.submit_operation(0, BattleFsm::ActionType::SELECT_SKILL, 0);
    a.submit_operation(1, BattleFsm::ActionType::NONE, 0);
    a.drive();
    auto& x = a.ctx();
    auto& y = b.ctx();
    auto& pipeline = x.damage_pipeline_;
    const auto cap = DamagePipeline::phase_bit(DamagePhase::CAP);
    const auto block = DamagePipeline::phase_bit(DamagePhase::BLOCK);
    x.resolvedDamage.defenderId = 0;
    x.resolvedDamage.isRed = true;
    x.resolvedDamage.skip_routine_block = false;
    x.resolvedDamage.final = 123;
    pipeline.run(&x, 1, 0, cap);
    // 克隆临时状态后，另一分支的 CAP 不应覆盖原分支快照。
    y.getPet(0).on_stage_storage = x.getPet(0).on_stage_storage;
    y.pipeline_valid_id[0] = x.pipeline_valid_id[0];
    y.pipeline_valid_id[1] = x.pipeline_valid_id[1];
    y.resolvedDamage = x.resolvedDamage;
    y.resolvedDamage.final = 77;
    pipeline.run(&y, 1, 0, cap);
    y.resolvedDamage.final = 0;
    pipeline.run(&y, 1, 0, block);
    CHECK_EQ(gaia_pet_int(&y, 0, kGaiaAccountKey), 77, "分支 B 独立入账");
    x.resolvedDamage.final = 0;
    pipeline.run(&x, 1, 0, block);
    CHECK_EQ(gaia_pet_int(&x, 0, kGaiaAccountKey), 123, "分支 A 快照未被 B 清除");
    pipeline.run(&x, 1, 0, block);
    CHECK_EQ(gaia_pet_int(&x, 0, kGaiaAccountKey), 123, "BLOCK 消费后不得重复入账");
    return 0;
}
