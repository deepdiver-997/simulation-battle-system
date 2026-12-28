// R12：按 9117 在同一 FSM 时点、同一成因对照 Normal / CleanupOnly。
// DB effect_icon 849（3550 → 1128）：https://github.com/SeerAPI/seer-unity-assets
// 沿用 090 C 组的两张阵票口径。普通死亡先殒再重判阵；特殊死亡只重判阵。
#include <array>

#include <entities/pet_factory.h>
#include <nlohmann/json.hpp>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;
using Policy = DefeatReactionPolicy;
constexpr int kMark = 1128;
constexpr int kHp = 3000;
constexpr int kDijun = 0;
constexpr int kOpp = 1;
constexpr int kFront = 0;
constexpr int kBench = 1;
constexpr State kDeathCheck = State::BATTLE_SECOND_MOVER_DEATH;

ElfPet load_pet(int id, std::array<int, 5> skills, int speed) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = skills;
    request.numerical_base = {100, 100, 1200, 1200, speed, kHp};
    return PetFactory::create_pet(request);
}

void park_at_death_check(ScenarioBattle& battle) {
    // 两边空过；只注入致命结果和策略，事件由真实 FSM 投递和对账。
    auto& ctx = battle.ctx();
    battle.submit_operation(0, Action::NONE, -1);
    ctx.debug_step_mode = true;
    battle.submit_operation(1, Action::NONE, -1);
    ctx.debug_step_mode = false;
    for (int i = 0; i < 64 && battle.state() != kDeathCheck && !ctx.need_input(); ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), kDeathCheck, "停在第二次死亡检查");
}

void inject_defeat(ScenarioBattle& battle, int side, int slot, Policy policy) {
    auto& ctx = battle.ctx();
    auto& pet = ctx.seerRobot[side].elfPets[slot];
    REQUIRE(pet.hp() > 0);
    pet.hp() = 0;
    CHECK_EQ(defeat_pet(&ctx, side, slot, 1 - side, DefeatCause::EFFECT, policy),
             DefeatResult::DEFEATED, "经 R12 击败原语裁定死亡");
}

void check_yun(Policy policy, unsigned seed, bool roll_passes, const ElfPet& dijun,
               const ElfPet& front, const ElfPet& bench, const ElfPet& empty) {
    int original_events = 0;
    int collateral_events = 0;
    ScenarioBattle battle({dijun, bench, empty, empty, empty, empty},
                          {front, bench, empty, empty, empty, empty});
    auto& ctx = battle.ctx();
    battle.start();
    park_at_death_check(battle);
    const int front_hp = ctx.getPet(kOpp).hp();
    const int bench_hp = ctx.seerRobot[kOpp].elfPets[kBench].hp();
    REQUIRE(bench_hp > 0);
    CHECK(!ctx.is_immune(kOpp, ImmunityType::HEAL_BLOCK, ctx.currentState), "对手两活，尚未封回血");

    const bool normal = policy == Policy::Normal;
    const bool collateral = normal && roll_passes;
    // 在 1128 arm 之后登记普通观察者：检查帝君原死亡事件的同一轮投递，
    // 不让后续场下死亡事件补做的重判掩盖普通路径的顺序错误。
    ctx.event_center_.register_watcher(
        EventType::EVENT_DEATH, kOpp, ctx.roundCount, 0, false,
        [&](BattleContext* wctx, const BattleEvent& ev) {
            if (ev.target == kDijun && ev.slot == kFront) {
                ++original_events;
                CHECK_EQ(collateral_events, 0, "场下死亡事件尚未投递");
                CHECK_EQ(wctx->seerRobot[kOpp].elfPets[kBench].hp(), collateral ? 0 : bench_hp,
                         "后登记的普通 watcher 已能观察到殒的结果");
                CHECK_EQ(wctx->is_immune(kOpp, ImmunityType::HEAL_BLOCK, wctx->currentState),
                         collateral, "同一原死亡事件内，阵已按殒之后的存活数重判");
            } else if (ev.target == kOpp && ev.slot == kBench) {
                ++collateral_events;
                CHECK_EQ(ev.actor, kDijun, "殒的场下击败归因于帝君");
                CHECK_EQ(ev.cause, static_cast<int>(DefeatCause::EFFECT), "殒的场下击败成因");
                CHECK_EQ(ev.defeat_reactions, Policy::Normal, "殒的场下击败仍走普通反应");
            }
        },
        WatcherScope::TEAM);

    // 只在注入前播种，不与此前 FSM 掷点耦合。MINSTD 首票 mod 100：47 → 29，90 → 30。
    ctx.seed_rng(seed);
    const auto draws_before = ctx.rng().draw_count();
    inject_defeat(battle, kDijun, kFront, policy);
    battle.step();  // 正常死亡检查及其 drain（包括场下死亡事件的下一波）。
    CHECK_EQ(ctx.rng().draw_count() - draws_before, normal ? (collateral ? 2U : 1U) : 0U,
             "普通殒掷 30%（成功后再选场下槽）；CleanupOnly 不消耗随机数");
    battle.drive();
    CHECK_EQ(battle.state(), State::CHOOSE_AFTER_DEATH, "帝君倒下后正常等待补位");
    CHECK_EQ(ctx.on_stage[kDijun], kFront, "尚未换下原死亡宿主");
    CHECK_EQ(ctx.getPet(kDijun).hp(), 0, "两种策略下帝君均实际死亡");
    CHECK_EQ(ctx.getPet(kOpp).hp(), front_hp, "殒不伤对手在场精灵");
    CHECK_EQ(ctx.seerRobot[kOpp].elfPets[kBench].hp(), collateral ? 0 : bench_hp,
             "只有通过普通殒判定才带走场下精灵");
    CHECK_EQ(original_events, normal ? 1 : 0, "普通 watcher 不接特殊死亡");
    CHECK_EQ(collateral_events, collateral ? 1 : 0, "殒的场下死亡仅投递一次");
    CHECK(!ctx.is_immune(kDijun, ImmunityType::BREAK, ctx.currentState), "唯一存活者不是帝君，不授免断");
}

void defeat_bench(ScenarioBattle& battle, int side, Policy policy) {
    park_at_death_check(battle);
    inject_defeat(battle, side, kBench, policy);
    battle.drive();
    CHECK_EQ(battle.state(), State::OPERATION_CHOOSE_SKILL_MEDICAMENT, "仅场下阵亡，无需补位");
}

void check_array_ticket(Policy policy, int side, ImmunityType type, const ElfPet& dijun,
                        const ElfPet& front, const ElfPet& bench, const ElfPet& empty) {
    ScenarioBattle battle({dijun, bench, empty, empty, empty, empty},
                          {front, bench, empty, empty, empty, empty});
    auto& ctx = battle.ctx();
    battle.start();
    CHECK(!ctx.is_immune(side, type, ctx.currentState), "双方开局各两活，无最后存活票");
    defeat_bench(battle, side, policy);
    CHECK(ctx.is_immune(side, type, ctx.currentState), "死亡事件后只剩一活，授阵票");
    // 只验证规则票的显示面；fullstate 其它区段有存量 JSON 拼接问题。
    const auto full = battle.dump();
    const auto key = full.find("\"ruleTickets\":[");
    REQUIRE(key != std::string::npos);
    const auto first = full.find('[', key);
    const auto last = full.find(']', first);
    REQUIRE(last != std::string::npos);
    const auto tickets = nlohmann::json::parse(full.substr(first, last - first + 1));
    int matching_tickets = 0;
    for (const auto& ticket : tickets) {
        if (ticket.at("subtype") == static_cast<int>(type) && ticket.at("target") == side
            && ticket.at("sourceEffectId") == kMark) {
            ++matching_tickets;
            CHECK(ticket.at("scope") == 1 && ticket.at("soul") == (type == ImmunityType::BREAK),
                  "阵票保留 TEAM 作用域及原 soul 分类");
        }
    }
    CHECK_EQ(matching_tickets, 1, "fullstate 恰有一张此类 1128 阵票");

    // 真实复活原语不发死亡事件；旧票仍在，下一次另一侧的死亡才触发重判撤票。
    CHECK(revive_pet(&ctx, side, kBench, kHp) > 0, "场下精灵复活，恢复为两活");
    CHECK(ctx.is_immune(side, type, ctx.currentState), "死亡重判前旧阵票仍在");
    defeat_bench(battle, 1 - side, policy);
    CHECK(!ctx.is_immune(side, type, ctx.currentState), "另一侧死亡也会重判并撤去旧阵票");
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto empty = PetFactory::create_empty_pet();
    const auto dijun = load_pet(3550, {31579, 25898, 25899, 31581, 31582}, 300);
    const auto front = load_pet(3, {10001, 10002, 10003, 10011, 10012}, 200);
    const auto bench = load_pet(6, {10004, 20010, 10018, 10024, 10046}, 400);
    CHECK_EQ(dijun.soulMark.id, kMark, "DB 默认装配真实 1128（31582 在第五槽）");
    CHECK_EQ(front.soulMark.id, 0, "对手在场宠不带魂印");
    CHECK_EQ(bench.soulMark.id, 0, "替补不带魂印");

    check_yun(Policy::Normal, 47, true, dijun, front, bench, empty);
    check_yun(Policy::Normal, 90, false, dijun, front, bench, empty);
    check_yun(Policy::CleanupOnly, 47, true, dijun, front, bench, empty);
    for (Policy policy : {Policy::Normal, Policy::CleanupOnly}) {
        check_array_ticket(policy, kDijun, ImmunityType::BREAK, dijun, front, bench, empty);
        check_array_ticket(policy, kOpp, ImmunityType::HEAL_BLOCK, dijun, front, bench, empty);
    }
}
