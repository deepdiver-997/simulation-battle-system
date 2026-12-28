// J339：技能 904 的四载体切片、自爆归因、次免跨替补、接棒护盾和封属。
// 口径依据：effect_info[904]；2148 队伍次免、2213 先结算攻击再扣自身（防同归留 1）。
// 图鉴：https://news.4399.com/gonglue/seer/tujian/996677.htm
// 克隆从纯 904 真实载体的死亡换宠决策点分支；既有魂印 2268 不在本次审计范围。

#include <algorithm>
#include <array>
#include <vector>

#include <abnormal-system/abnormal-types.h>
#include <entities/pet_factory.h>
#include <fsm/local_battle_control.h>
#include <nlohmann/json.hpp>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::make_party;
using scenario::make_pet;
using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;

constexpr int kDestruct = 904;
constexpr int kMisti = 19473;
constexpr int kLianyu = 28433;
constexpr int kJay = 38366;
constexpr int kPlain = 10001;
constexpr int kGrowl = 20002;
constexpr int kHp = 12000;
constexpr int kPhysicalAttack = 0;
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);

ElfPet pet(int id, int skill, int speed, int attack = 600, int hp = kHp) {
    auto p = make_pet(id, "接棒场景", {skill, kPlain, kPlain, kPlain, kPlain}, speed, attack, hp);
    scenario::set_crit_sixteenths(p, 0);
    p.skills[0].must_hit = true;
    return p;
}

std::array<ElfPet, 6> team(const ElfPet& lead) {
    auto roster = make_party(pet(2, kPlain, 300));
    roster[0] = lead;
    return roster;
}

void turn(ScenarioBattle& battle, Action own, Action foe, int own_slot = 0, int foe_slot = 0) {
    battle.submit_operation(0, own, own_slot);
    battle.submit_operation(1, foe, foe_slot);
    battle.drive();
}

int count_ticket(const BattleContext& ctx, RuleCategory category, int subtype) {
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id == kDestruct && ticket.category == category && ticket.subtype == subtype) {
            return category == RuleCategory::IMMUNE ? ticket.remaining_counts : ticket.remaining_rounds;
        }
    }
    return 0;
}

int anomaly_immunity(const BattleContext& ctx) {
    return count_ticket(ctx, RuleCategory::IMMUNE, static_cast<int>(ImmunityType::ANOMALY));
}

int attribute_seal(const BattleContext& ctx) {
    return count_ticket(ctx, RuleCategory::SEAL, static_cast<int>(SealKind::SEAL_ATTRIBUTE));
}

void check_slices() {
    struct Carrier { int skill; int immunities; int shield; int rounds; };
    for (const auto& row : {Carrier{kMisti, 1, 500, 3}, Carrier{kLianyu, 1, 300, 2},
                            Carrier{30789, 1, 500, 3}, Carrier{kJay, 2, 777, 2}}) {
        const Skills skill(row.skill);
        const auto& records = skill.rawEffectRecords();
        const auto it = std::find_if(records.begin(), records.end(), [](const auto& record) {
            return record.effect_id == kDestruct;
        });
        REQUIRE(it != records.end());
        CHECK(it->args == std::vector<int>({row.immunities, row.shield, row.rounds}),
              "载体 " + std::to_string(row.skill) + " 正确切出次免、护盾与封属");
    }
}

void check_destruct_and_relay() {
    ScenarioBattle battle(team(pet(4676, kMisti, 300)), team(pet(3, kGrowl, 100)));
    auto& ctx = battle.ctx();
    ctx.enable_tape(true);
    battle.start();
    (void)seal_skill(&ctx, 1, 0, 1125, /*attribute=*/true, /*attack=*/false, /*count=*/0, 8);
    CHECK(ctx.rule_center_.has_round_type(1), "对手开局有可清的封属票（不挡堕之绝响的攻击）");
    turn(battle, Action::SELECT_SKILL, Action::NONE);
    CHECK_EQ(ctx.seerRobot[0].elfPets[0].hp(), 0, "堕之绝响完整结算红伤后消耗全部自身体力");
    CHECK(battle.pet(1).hp() > 0 && battle.pet(1).hp() < kHp, "对手吃本技红伤且未倒地");
    CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH, "己方进入死亡替补决策");
    CHECK(!ctx.rule_center_.has_round_type(1), "清掉对手的回合类票");
    CHECK_EQ(anomaly_immunity(ctx), 1, "施放时即授己方团队次免");
    CHECK_EQ(attribute_seal(ctx), 0, "未接棒前不封属");
    const auto before = nlohmann::json::parse(battle.dump());
    const auto& pending = before.at("storage").at("battle");
    CHECK(std::any_of(pending.begin(), pending.end(), [](const auto& slot) {
        return slot.value("name", "") == "自爆接棒(方0)" && slot.at("value") == "待接棒";
    }), "fullstate 显示本方待接棒，不泄漏内部句柄");
    int death_count = 0;
    for (const auto& sample : ctx.tape_.samples()) {
        for (const auto& event : sample.events) {
            if (event.type == EventType::EVENT_DEATH && event.target == 0) {
                CHECK(event.actor == 1 && event.slot == 0 &&
                          event.cause == static_cast<int>(DefeatCause::HP_CONSUME),
                      "自爆通过体力消耗漏斗登记，不是对手反伤或普通击杀");
                ++death_count;
            }
        }
    }
    CHECK_EQ(death_count, 1, "施放者只登记一次死亡");

    battle.submit_operation(0, Action::CHOOSE_PET, 1);
    CHECK_EQ(battle.pet(0).shield_bank_.total(), 500, "下只收到 500 点红伤护盾");
    CHECK_EQ(battle.pet(0).hood_bank_.total(), 0, "不附赠粉伤护罩");
    CHECK_EQ(attribute_seal(ctx), 3, "接棒才开始 3 回合封属窗");
    CHECK_EQ(anomaly_immunity(ctx), 1, "死亡换宠不清团队次免");
    const auto after = nlohmann::json::parse(battle.dump());
    const auto& tickets = after.at("ruleTickets");
    CHECK(std::any_of(tickets.begin(), tickets.end(), [](const auto& ticket) {
        return ticket.at("sourceEffectId") == kDestruct &&
               ticket.at("category") == static_cast<int>(RuleCategory::SEAL) &&
               ticket.at("subtype") == static_cast<int>(SealKind::SEAL_ATTRIBUTE) &&
               ticket.at("target") == 1 && ticket.at("rounds") == 3;
    }), "fullstate 显示归属 904 的对手封属票");
    CHECK(apply_anomaly(&ctx, 0, kBurn, 2, 1) == ApplyAnomalyResult::TARGET_IMMUNE,
          "接棒宠受到第一个现代异常时消费团队次免");
    CHECK_EQ(anomaly_immunity(ctx), 0, "次免只挡一次");
    for (int round = 0; round < 3; ++round) {
        turn(battle, Action::NONE, Action::SELECT_SKILL);
        CHECK_EQ(ctx.ability_levels[0][kPhysicalAttack], 0, "封属期鸣叫无法弱化");
    }
    CHECK_EQ(attribute_seal(ctx), 0, "封属到期");
    turn(battle, Action::NONE, Action::SELECT_SKILL);
    CHECK_EQ(ctx.ability_levels[0][kPhysicalAttack], -1, "到期后鸣叫重新生效");
    turn(battle, Action::CHOOSE_PET, Action::NONE, 2);
    CHECK_EQ(battle.pet(0).shield_bank_.total(), 0, "再下一只不领盾");
    CHECK_EQ(attribute_seal(ctx), 0, "再下一只不刷新封属");
}

void check_other_carriers() {
    {
        ScenarioBattle battle(team(pet(4552, kLianyu, 300)), team(pet(3, kPlain, 100)));
        battle.start();
        auto& ctx = battle.ctx();
        ctx.seerRobot[0].elfPets[2].hp() -= 500;
        (void)stat_change(&ctx, 1, kPhysicalAttack, 1);
        turn(battle, Action::SELECT_SKILL, Action::NONE);
        CHECK_EQ(ctx.seerRobot[0].elfPets[0].hp(), 0, "属性载体也在行动后自爆");
        CHECK_EQ(ctx.ability_levels[1][kPhysicalAttack], 0, "载体原有 805 消强仍生效");
        const auto& moves = battle.pet(1).skills;
        CHECK_EQ(std::count_if(moves.begin(), moves.end(), [](const Skills& s) { return s.pp == 0; }),
                 3, "805 消强后清三项 PP");
        CHECK_EQ(ctx.seerRobot[0].elfPets[2].hp(), kHp - 300, "同载体 1955 照常恢复场下 200");
        battle.submit_operation(0, Action::CHOOSE_PET, 1);
        CHECK_EQ(battle.pet(0).shield_bank_.total(), 300, "属性载体用自己的盾量参数");
        CHECK_EQ(attribute_seal(ctx), 2, "属性载体用自己的封属参数");
    }
    {
        auto lead = pet(4895, kJay, 300);
        lead.skills[0].must_hit = false;
        lead.skills[0].accuracy = 0;
        ScenarioBattle battle(team(lead), team(pet(3, kPlain, 100)));
        battle.start();
        turn(battle, Action::SELECT_SKILL, Action::NONE);
        CHECK_EQ(battle.pet(0).hp(), kHp, "非必中载体 Miss 不自爆");
        CHECK_EQ(battle.pet(1).hp(), kHp, "Miss 对照没有落下红伤");
        CHECK_EQ(anomaly_immunity(battle.ctx()), 0, "Miss 不挂团队次免");
    }
    {
        ScenarioBattle battle(team(pet(4676, kMisti, 300)), team(pet(3, kPlain, 100, 1, 1)));
        battle.start();
        turn(battle, Action::SELECT_SKILL, Action::NONE);
        auto& ctx = battle.ctx();
        CHECK_EQ(battle.pet(1).hp(), 0, "本次攻击先击倒对手");
        CHECK_EQ(battle.pet(0).hp(), 1, "伤后自爆防同归留 1 点");
        CHECK(!ctx.is_death_registered(0, 0), "留血不登记己方死亡");
        battle.submit_operation(1, Action::CHOOSE_PET, 1);
        CHECK_EQ(battle.pet(1).shield_bank_.total(), 0, "对手补位不会消费本方接棒");
        CHECK_EQ(attribute_seal(ctx), 0, "对手补位不提前开封属");
        turn(battle, Action::CHOOSE_PET, Action::NONE, 1);
        CHECK_EQ(battle.pet(0).shield_bank_.total(), 500, "本方随后主动登场仍可领取传承");
        CHECK(attribute_seal(ctx) > 0, "本方登场开启封属");
    }
}

void check_clone_at_replacement() {
    LocalBattleControl battle;
    const auto root = battle.start({SeerRobot(team(pet(4895, kJay, 300))),
                                    SeerRobot(team(pet(3, kPlain, 100)))}, 9111u, 0, true);
    CHECK(root, root.error);
    const auto submit = [&](LocalBattleControl::Id id, int side, BattleCloneAction action, int index = 0) {
        const auto result = battle.submit(id, side, action, index);
        CHECK(result.primary.ok, result.primary.error);
    };
    submit(root.id, 0, BattleCloneAction::SelectSkill);
    submit(root.id, 1, BattleCloneAction::Skip);
    const auto* pending = battle.context(root.id);
    REQUIRE(pending != nullptr);
    CHECK(pending->need_input() && pending->currentState == State::CHOOSE_AFTER_DEATH,
          "真实开局用最终杰作，停在自身死亡换宠决策");
    CHECK_EQ(anomaly_immunity(*pending), 2, "真实物攻载体授两次团队免疫");
    const auto fork = battle.clone(root.id);
    CHECK(fork, fork.error);
    submit(fork.id, 0, BattleCloneAction::ChoosePet, 2);
    const auto* source = battle.context(root.id);
    const auto* branch = battle.context(fork.id);
    REQUIRE(source && branch);
    CHECK(source->currentState == State::CHOOSE_AFTER_DEATH && source->on_stage[0] == 0,
          "分支先换宠，母局仍待输入");
    CHECK_EQ(source->seerRobot[0].elfPets[2].shield_bank_.total(), 0, "分支不改母局场下护盾");
    CHECK_EQ(attribute_seal(*source), 0, "分支不提前封母局对手");
    CHECK_EQ(branch->on_stage[0], 2, "分支选中替补二");
    CHECK_EQ(branch->seerRobot[0].elfPets[2].shield_bank_.total(), 777, "分支替补二独立继承盾");
    CHECK_EQ(attribute_seal(*branch), 2, "分支独立开启 2 回合封属");
    submit(root.id, 0, BattleCloneAction::ChoosePet, 1);
    source = battle.context(root.id);
    REQUIRE(source != nullptr);
    CHECK_EQ(source->on_stage[0], 1, "母局选中替补一");
    CHECK_EQ(source->seerRobot[0].elfPets[1].shield_bank_.total(), 777, "母局替补一仍可领取一次");
    CHECK_EQ(source->seerRobot[0].elfPets[2].shield_bank_.total(), 0, "母局不领两次");
    CHECK_EQ(battle.context(fork.id)->seerRobot[0].elfPets[1].shield_bank_.total(), 0, "选择不串分支");
    for (int i = 0; i < 3; ++i) {
        for (const auto id : {root.id, fork.id}) {
            submit(id, 0, BattleCloneAction::Skip);
            submit(id, 1, BattleCloneAction::Skip);
            CHECK_EQ(attribute_seal(*battle.context(id)), std::max(1 - i, 0), "两局独立扣窗并到期");
            CHECK_EQ(anomaly_immunity(*battle.context(id)), 2, "空过不消耗传承后的两次免疫");
        }
    }
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    check_slices();
    check_destruct_and_relay();
    check_other_carriers();
    check_clone_at_replacement();
}
