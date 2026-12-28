// J338：盖亚战·神罡不灭（29045）的 1693。按 DB 实际切片和 1213 窗口先例；
// 《赛学选修6》逐段判定体力与护罩，任一变化都不补真伤：
// https://www.bilibili.com/opus/935724561825005572
// 完整载体测行为；克隆律只保留同一 DB 节点，避免存量 2301 等未审支链掩盖本次准入。

#include <algorithm>
#include <array>
#include <mutex>
#include <vector>

#include <entities/pet_factory.h>
#include <fsm/battle_clone.h>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::make_party;
using scenario::make_pet;
using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;

constexpr int kShenGang = 29045;
constexpr int kQuietMove = 20002;
constexpr int kWindow = 1693;
constexpr int kHp = 6000;
constexpr int kPink = kHp / 3;
constexpr int kTrue = 250;

ElfPet pet(int side, bool isolated = false, bool caster_last = false) {
    auto p = make_pet(side == 0 ? 4766 : 2, side == 0 ? "盖亚" : "对手",
                      {side == 0 ? kShenGang : kQuietMove, kQuietMove, kQuietMove,
                       kQuietMove, kQuietMove},
                      (side == 0) != caster_last ? 300 : 100, 1, kHp);
    for (auto& skill : p.skills) {
        skill.must_hit = true;
        if (isolated) {
            skill.with_forked_body([&](SharedSkillBody& body) {
                for (auto& [branch, nodes] : body.effectBranches) {
                    std::erase_if(nodes, [&](const SkillEffectNode& node) {
                        return skill.id != kShenGang || node.effect.id != kWindow;
                    });
                }
                body.selection_effects_.clear();
            });
        }
    }
    return p;
}

void turn(ScenarioBattle& battle, int slot, Action foe = Action::NONE) {
    battle.submit_operation(0, slot >= 0 ? Action::SELECT_SKILL : Action::NONE, slot >= 0 ? slot : 0);
    battle.submit_operation(1, foe, 0);
    battle.drive();
}

void check_slices() {
    struct Carrier { int skill; int rounds; int supplement; };
    for (const auto& row : {Carrier{27585, 3, 300}, Carrier{27997, 4, 300},
                            Carrier{28288, 4, 300}, Carrier{kShenGang, 3, kTrue}}) {
        const Skills skill(row.skill);
        const auto& records = skill.rawEffectRecords();
        const auto it = std::find_if(records.begin(), records.end(), [](const auto& record) {
            return record.effect_id == kWindow;
        });
        REQUIRE(it != records.end());
        CHECK(it->args == std::vector<int>({row.rounds, 3, row.supplement}),
              "载体 " + std::to_string(row.skill) + " 按实际 loader 切出回合、分母、真伤");
    }
}

void check_window() {
    for (bool last : {false, true}) {
        ScenarioBattle battle(make_party(pet(0, false, last)), make_party(pet(1, false, last)));
        battle.start();
        turn(battle, 0);
        CHECK_EQ(battle.pet(1).hp(), kHp, "R1 真实载体只武装");
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hp(), kHp - kPink, "R2 使用无伤害属性技，追加 1/3 且只触发一次");
        turn(battle, -1, Action::SELECT_SKILL);
        CHECK_EQ(battle.pet(1).hp(), kHp - kPink, "R3 仅对手用技，不触发己方窗口");
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hp(), kHp - 2 * kPink, "R4 窗口最后一轮仍触发");
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hp(), kHp - 2 * kPink, "R5 到期不再附伤");
    }
}

void check_defense() {
    {
        ScenarioBattle battle(make_party(pet(0)), make_party(pet(1)));
        battle.start();
        turn(battle, 0);
        battle.ctx().grant_immunity(1, ImmunityType::PINK_DAMAGE, coverage_all(), 0, 0, 0,
                                    false, EffectScope::ON_STAGE, 1);
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hp(), kHp - kTrue, "次免粉伤使原段无变化，只补 250 真伤");
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hp(), kHp - kTrue - kPink, "次免被消费后，恢复正常百分比伤害");
    }
    {
        ScenarioBattle battle(make_party(pet(0)), make_party(pet(1)));
        battle.start();
        turn(battle, 0);
        battle.pet(1).hood_bank_.add(0, kPink + 100, kWindow, 0);
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hood_bank_.total(), 100, "护罩全吸收了百分比段");
        CHECK_EQ(battle.pet(1).hp(), kHp, "体力不变但护罩减少，不补真伤");
    }
    {
        ScenarioBattle battle(make_party(pet(0)), make_party(pet(1)));
        battle.start();
        turn(battle, 0);
        auto& ctx = battle.ctx();
        ctx.register_pink_damage_effect(PinkDamagePhase::REDUCE_EXTRA, 1,
            [](BattleContext* c, int) { c->resolvedPink.final = 0; });
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hp(), kHp - kTrue, "减粉归零使体力、护罩均不变，没有免疫票也补真伤");
    }
    {
        ScenarioBattle battle(make_party(pet(0)), make_party(pet(1)));
        battle.start();
        turn(battle, 0);
        battle.pet(1).hp() -= kPink;
        auto& ctx = battle.ctx();
        ctx.register_pink_damage_effect(PinkDamagePhase::REDUCE_EXTRA, 1,
            [](BattleContext* c, int owner) {
                (void)heal_amount(c, owner, c->resolvedPink.final);
                c->resolvedPink.final = 0;
            });
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hp(), kHp, "转化使体力增加，也不补真伤");
    }
    {
        ScenarioBattle battle(make_party(pet(0)), make_party(pet(1)));
        battle.start();
        turn(battle, 0);
        (void)break_round_effects(&battle.ctx(), 0);
        turn(battle, 1);
        CHECK_EQ(battle.pet(1).hp(), kHp, "断回合使窗口失效");
    }
}

class CloneSource {
    struct Control final : scenario::StubControlBlock, BattleCloneControl {
        const BattleContext* source = nullptr;
        const BattleFsm* engine = nullptr;
        bool clone_source_certified(const BattleContext& ctx, const BattleFsm& fsm) const noexcept override {
            return source == &ctx && engine == &fsm && ctx.control_block_ == this;
        }
    } control_;
    BattleFsm fsm_{false};
    const std::array<SeerRobot, 2> robots_{SeerRobot(make_party(pet(0, true))),
                                         SeerRobot(make_party(pet(1, true)))};

public:
    BattleContext ctx{&control_, robots_.data(), false, 9110u};

    CloneSource() {
        control_.source = &ctx;
        control_.engine = &fsm_;
        ctx.effect_arg_fail_fast = true;
        ctx.enable_tape(true);
        fsm_.run(&ctx);
    }

    BattleCloneResult submit(int side, Action action, int slot = 0) {
        const int packet[] = {side, static_cast<int>(action), slot, 0};
        const auto* bytes = reinterpret_cast<const char*>(packet);
        ctx.m_buffer.assign(bytes, bytes + sizeof(packet));
        ctx.is_empty = false;
        fsm_.run(&ctx);
        return {true, {}};
    }
};

void check_clone() {
    CloneSource source;
    source.submit(0, Action::SELECT_SKILL, 0);
    source.submit(1, Action::NONE);
    auto& ctx = source.ctx;
    CHECK(ctx.need_input() && ctx.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT,
          "真实开局、施法后停在下一轮的输入点");
    CHECK_EQ(ctx.getPet(1).hp(), kHp, "克隆前窗口尚未结算");
    std::string error;
    std::unique_ptr<BattleCloneBranch> branch;
    {
        std::lock_guard lock(ctx.run_mutex);
        branch = BattleClone::owned_at_decision(ctx, error);
    }
    CHECK(branch != nullptr, error);
    auto& fork = branch->context();
    CHECK(fork.tape_.samples() == ctx.tape_.samples(), "克隆保留开局和武装的事件带");

    const std::array<bool, 4> cast{true, false, true, true};
    const std::array<int, 4> hp{kHp - kPink, kHp - kPink, kHp - 2 * kPink, kHp - 2 * kPink};
    for (std::size_t i = 0; i < cast.size(); ++i) {
        const int source_round = ctx.roundCount;
        const int source_hp = ctx.getPet(1).hp();
        const int source_pp = ctx.getPet(0).skills[1].pp;
        const auto source_rng = ctx.rng().state();
        const auto source_tape_size = ctx.tape_.samples().size();
        const auto pick = branch->submit(0, cast[i] ? BattleCloneAction::SelectSkill : BattleCloneAction::Skip, 1);
        CHECK(pick.ok, pick.error);
        const auto replay = branch->submit(1, BattleCloneAction::Skip);
        CHECK(replay.ok, replay.error);
        CHECK(ctx.roundCount == source_round && ctx.getPet(1).hp() == source_hp &&
                  ctx.getPet(0).skills[1].pp == source_pp && ctx.rng().state() == source_rng &&
                  ctx.tape_.samples().size() == source_tape_size,
              "先推进分支不会改变母局的体力、PP、随机状态和事件带");
        source.submit(0, cast[i] ? Action::SELECT_SKILL : Action::NONE, 1);
        const auto primary = source.submit(1, Action::NONE);
        const auto difference = compare_battle_mirror_step(ctx, fork, primary, replay);
        CHECK(difference.empty(), difference);
        CHECK_EQ(fork.roundCount, source_round + 1, "分支恰好推进一轮");
        CHECK_EQ(fork.getPet(1).hp(), hp[i], "活动窗口复制后按时结算、空过和到期");
    }
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    check_slices();
    check_window();
    check_defense();
    check_clone();
}
