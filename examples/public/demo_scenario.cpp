// 公开示例：自制魂印在登场时给自己加 10 点护盾（见 demo_mark.h）。
// 同一阵容、同一种子，比较带盾与无盾时同一招造成的实际体力损失。
#include <iostream>

#include "bare_pet.h"
#include "demo_mark.h"
#include "public_harness.h"

using namespace examples;

namespace {
ElfPet demo_pet(int id, const std::string& name, int speed, SoulMark mark = {}) {
    const auto strike = skill_bare(10001, "撞击", 100);
    return pet_bare(id, name, {strike, strike, strike, strike, strike},
                    /*atk=*/100, /*hp=*/1000, speed, std::move(mark));
}

int hit_defender(Battle& battle) {
    const int hp_before = battle.ctx().getPet(0).hp();
    battle.submit(0, BattleFsm::ActionType::NONE, -1);
    battle.submit(1, BattleFsm::ActionType::SELECT_SKILL, 0);
    return hp_before - battle.ctx().getPet(0).hp();
}
}

int main() {
    register_demo_mark();
    constexpr unsigned int seed = 1234;
    constexpr int shield = 10;
    const auto attacker = party_of(demo_pet(2, "攻击方", 100));

    SoulMark mark(kDemoMarkId, "示例魂印", "演示：登场获得 10 点护盾");
    Battle protected_battle(party_of(demo_pet(1, "防守方", 200, std::move(mark))), attacker);
    protected_battle.ctx().seed_rng(seed);
    protected_battle.start();
    check_eq(protected_battle.ctx().getPet(0).shield_bank_.total(), shield, "示例魂印：登场获得 10 点护盾");
    const int protected_loss = hit_defender(protected_battle);
    check_eq(protected_battle.ctx().getPet(0).shield_bank_.total(), 0, "示例魂印：护盾被这一刀打空");

    Battle control(party_of(demo_pet(1, "防守方", 200)), attacker);
    control.ctx().seed_rng(seed);
    control.start();
    const int control_loss = hit_defender(control);
    check_true(control_loss > shield, "无盾对照：这一击足以打空护盾");
    check_eq(control_loss - protected_loss, shield, "示例魂印：相同攻击只少扣 10 点体力");

    std::cout << "examples/public demo PASS（断言 " << check_count() << " 条）" << std::endl;
    return 0;
}
