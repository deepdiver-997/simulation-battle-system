// J343：2388 的自耗取当前体力，属性伤害取上限；effect_info 三参、两条真实载体。
// 属性伤害在技能效果后按系别克制结算：https://www.bilibili.com/opus/1228100161218019337

#include <algorithm>
#include <tuple>
#include <vector>

#include <entities/pet_factory.h>
#include <fsm/local_battle_control.h>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::make_party;
using scenario::make_pet;
using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;

constexpr int kEffect = 2388;
constexpr int kDarkMove = 29500;
constexpr int kAncientMove = 29246;
constexpr int kPlain = 10001;
constexpr int kDance = 20010;
constexpr int kWeakness = static_cast<int>(AbnormalStatusId::Weakness);
constexpr int kPsychic = 10;
constexpr int kFlying = 4;
constexpr int kMaxHp = 4000;
constexpr int kFoeHp = 8000;

ElfPet carrier(int move, bool isolated = false) {
    auto pet = make_pet(move == kDarkMove ? 4924 : 3741, "自耗属性伤害",
                        {move, kPlain, kPlain, kPlain, kPlain}, 300, 1, kMaxHp);
    pet.skills[0].must_hit = true;
    if (isolated) {
        pet.skills[0].with_forked_body([](SharedSkillBody& body) {
            for (auto& [branch, nodes] : body.effectBranches) {
                std::erase_if(nodes, [](const SkillEffectNode& node) { return node.effect.id != kEffect; });
            }
            body.selection_effects_.clear();
        });
    }
    return pet;
}

ElfPet defender(int elem, int speed = 100) {
    auto pet = make_pet(2, "属性伤害靶", {kDance, kPlain, kPlain, kPlain, kPlain}, speed, 1, kFoeHp);
    pet.elementalAttributes = {elem, 0};
    return pet;
}

void check_slice(int move, const std::vector<int>& expected) {
    const Skills skill(move);
    const auto& records = skill.rawEffectRecords();
    const auto row = std::find_if(records.begin(), records.end(), [](const auto& e) { return e.effect_id == kEffect; });
    REQUIRE(row != records.end());
    CHECK(row->args == expected, "三参按真实载体链切出");
}

void play(ScenarioBattle& b, Action foe = Action::NONE) {
    b.submit_operation(0, Action::SELECT_SKILL, 0);
    b.submit_operation(1, foe, 0);
    b.drive();
}

void check_full_carrier(int move, bool second) {
    const bool dark = move == kDarkMove;
    const int initial = dark ? 2003 : 1299;
    const int dealt = dark ? 2800 : 4000;
    ScenarioBattle b(make_party(carrier(move)), make_party(defender(dark ? kPsychic : kFlying, second ? 900 : 100)));
    auto& ctx = b.ctx();
    ctx.enable_tape(true);
    b.start();
    b.pet(0).hp() = initial;
    b.pet(0).shield_bank_.add(0, 250, 48, 0);
    b.pet(0).hood_bank_.add(0, 250, 48, 0);
    b.pet(1).shield_bank_.add(0, 500, 48, 0);
    b.pet(1).hood_bank_.add(0, 500, 48, 0);
    if (dark) {
        // 衰弱不先扣血，避免把独立的异常伤害混入 2388 的当前体力自耗。
        CHECK(apply_anomaly(&ctx, 0, kWeakness, 4, 1) == ApplyAnomalyResult::SUCCESS, "自解前真实衰弱");
    }
    play(b, second ? Action::SELECT_SKILL : Action::NONE);
    CHECK(!ctx.has_active_abnormal_status(0, kWeakness), "命中后解除自身原有衰弱");
    CHECK_EQ(b.pet(0).hp(), initial - initial * 35 / 100, "当前体力自耗，自身无异常也照常支付");
    CHECK_EQ(b.pet(0).shield_bank_.total(), 250, "自耗不走红伤护盾");
    CHECK_EQ(b.pet(0).hood_bank_.total(), 250, "自耗不走粉伤护罩");
    CHECK_EQ(b.pet(1).hp(), kFoeHp - dealt, "最大体力乘载体比例及正确系别克制");
    CHECK_EQ(b.pet(1).shield_bank_.total(), 500, "属性伤害绕普通护盾");
    CHECK_EQ(b.pet(1).hood_bank_.total(), 500, "属性伤害绕普通护罩");
    int events = 0;
    for (const auto& sample : ctx.tape_.samples()) {
        for (const auto& ev : sample.events) {
            if (ev.type != EventType::EVENT_TAKE_DAMAGE) continue;
            CHECK_EQ(ev.actor, 0, "自耗不生成伤害事件");
            CHECK_EQ(ev.target, 1, "伤害只落原目标");
            CHECK_EQ(ev.damage_kind, static_cast<int>(DamageKind::ATTRIBUTE), "不是普攻、百分比粉或真伤");
            CHECK_EQ(ev.amount, dealt, "单次属性段实际落血");
            CHECK_EQ(ev.state, static_cast<int>(second ? State::BATTLE_SECOND_ATTACK_DAMAGE
                                                        : State::BATTLE_FIRST_ATTACK_DAMAGE),
                     "本次先手/后手的技能效果全部结束后结算");
            ++events;
        }
    }
    CHECK_EQ(events, 1, "属性段只触发一次");
}

void check_sealed() {
    ScenarioBattle b(make_party(carrier(kDarkMove)), make_party(defender(kPsychic)));
    auto& ctx = b.ctx();
    b.start();
    b.pet(0).hp() = 2003;
    (void)seal_skill(&ctx, 1, 0, 1125, /*attribute=*/true, /*attack=*/false, /*count=*/0, 3);
    play(b);
    CHECK_EQ(b.pet(0).hp(), 2003, "被封属不支付，未武装属性伤害");
    CHECK_EQ(b.pet(1).hp(), kFoeHp, "被封属不附加属性伤害");
}

void check_clone() {
    auto lead = carrier(kDarkMove, true);
    lead.hp() = 2003;
    LocalBattleControl b;
    const auto root = b.start({SeerRobot(make_party(lead)), SeerRobot(make_party(defender(kPsychic)))}, 9115u, 0, true);
    REQUIRE(root);
    const auto state = [&](LocalBattleControl::Id id) {
        const auto* ctx = b.context(id);
        REQUIRE(ctx != nullptr);
        CHECK(ctx->need_input() && ctx->currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT,
              "母子局都在真实决策点");
        const auto& own = ctx->seerRobot[0].elfPets[ctx->on_stage[0]];
        const auto& foe = ctx->seerRobot[1].elfPets[ctx->on_stage[1]];
        return std::tuple{own.hp(), foe.hp(), own.skills[0].pp, ctx->roundCount, ctx->rng().state()};
    };
    const auto turn = [&](LocalBattleControl::Id id, bool use) {
        auto result = b.submit(id, 0, use ? BattleCloneAction::SelectSkill : BattleCloneAction::Skip, 0);
        CHECK(result.primary.ok, result.primary.error);
        result = b.submit(id, 1, BattleCloneAction::Skip);
        CHECK(result.primary.ok, result.primary.error);
    };
    turn(root.id, true);
    CHECK_EQ(std::get<0>(state(root.id)), 1302, "克隆前真实支付一次");
    CHECK_EQ(std::get<1>(state(root.id)), 5200, "克隆前真实造成一次属性段");
    const auto branch = b.clone(root.id);
    CHECK(branch, branch.error);
    CHECK(state(branch.id) == state(root.id), "初始分支与母局一致");
    for (bool use : {false, true, false}) {
        const auto before = state(root.id);
        turn(branch.id, use);
        CHECK(state(root.id) == before, "仅推进克隆时母局不变");
        CHECK_EQ(std::get<0>(state(branch.id)), std::get<0>(before) - (use ? 455 : 0),
                 "副本按当下体力支付，跳过回合不重复支付");
        CHECK_EQ(std::get<1>(state(branch.id)), std::get<1>(before) - (use ? 2800 : 0),
                 "副本再次实际造成属性伤害，跳过回合不残留");
        turn(root.id, use);
        CHECK(state(branch.id) == state(root.id), "逐轮比较母子局体力、PP、回合和 RNG");
    }
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    check_slice(kDarkMove, {35, 35, 13});
    check_slice(kAncientMove, {35, 50, 18});
    check_full_carrier(kDarkMove, false);
    check_full_carrier(kDarkMove, true);
    check_full_carrier(kAncientMove, false);
    check_sealed();
    check_clone();
}
