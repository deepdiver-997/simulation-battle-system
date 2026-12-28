// R12：艾夏拉 3673 / 魂印 1249「常之惩」，DB effect_icon 935：
// https://github.com/SeerAPI/seer-unity-assets
// 对照只改所选技能：低速艾夏拉以灵剑封魂 (+3) 赢先手、移形换影 (+1) 输先手
// （即使常之劫再加 1）。睡眠跳过技能流程，但赢先手的一局仍应武装。
// 双方走真 FSM；对手用真实红伤打到 0，核对正式死亡前后、两种消除及睡眠。
#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include <effects/continuousEffect.h>
#include <entities/pet_factory.h>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;
using Policy = DefeatReactionPolicy;
constexpr int kSelf = 0;
constexpr int kFoe = 1;
constexpr int kFront = 0;
constexpr int kMark = 1249;
constexpr int kAishala = 3673;
constexpr int kArmedKey = 124902;
constexpr int kHigh = 0;  // 32336，+3
constexpr int kLow = 1;   // 32339，+1
constexpr int kRed = 10031;  // 佯攻：+2、命中 100、无附带效果
constexpr int kHp = 8000;
constexpr int kSleep = static_cast<int>(AbnormalStatusId::Sleep);
constexpr int kAtk = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kDef = static_cast<int>(NumericalPropertyIndex::DEFENSE);
constexpr State kInput = State::OPERATION_CHOOSE_SKILL_MEDICAMENT;

ElfPet load_pet(int id, std::array<int, 5> skills, int speed, bool trust_bar = false) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = skills;
    request.numerical_base = {1200, 100, 100, 100, speed, kHp};
    request.trust_bar = trust_bar;
    return PetFactory::create_pet(request);
}

void step_to(ScenarioBattle& battle, State target) {
    for (int i = 0; i < 64 && battle.state() != target && !battle.ctx().need_input() &&
                    battle.state() != State::FINISHED; ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), target, "真 FSM 到达指定时点");
}

EffectResult probe(BattleContext*, const EffectArgs&) { return EffectResult::kOk; }

void grant_breakable_window(BattleContext& ctx) {
    constexpr int kProbe = 9124;
    constexpr int kDuration = 9;
    constexpr State kState = State::BATTLE_OLD_ROUND_END_2;
    Effect effect(kProbe, 0, kFoe, kDuration, EffectArgs{}, &probe);
    auto node = std::make_unique<ContinuousEffect>(effect, kState, kFoe, kDuration,
                                                   ctx.roundCount);
    node->source_id_ = kProbe;
    ctx.register_skill_effect(kState, kFoe, std::move(node));
    REQUIRE(ctx.has_round_effects(kFoe));
}

void check_armed_display(const ScenarioBattle& battle, bool expected) {
    // fullstate 的无关段不参与断言。按 key 找登记项，不把中文显示名写死。
    const auto full = battle.dump();
    const auto at = full.find("{\"key\":" + std::to_string(kArmedKey) + ",");
    CHECK_EQ(at != std::string::npos, expected, "fullstate 只在真的武装后公布 124902");
    if (expected) {
        const auto end = full.find('}', at);
        REQUIRE(end != std::string::npos);
        const auto entry = full.substr(at, end - at);
        CHECK(entry.find("\"name\":\"") != std::string::npos &&
              entry.find("\"value\":\"") != std::string::npos &&
              entry.find("\"value\":\"?\"") == std::string::npos,
              "武装项有 STATE_DISPLAY_FN 名称且能解码");
    }
}

enum class Lethal { Normal, Saved, Cleanup, Suppressed };

struct Case {
    const char* name;
    bool wins_first = true;
    bool break_guard = false;
    bool boost_guard = false;
    bool sleep_guard = false;
    bool boss = false;
    Lethal lethal = Lethal::Normal;
    bool start_burn = false;
    bool invalidate_after_arm = false;
};

void run_case(const Case& test, const ElfPet& aishala, const ElfPet& foe,
              const ElfPet& reserve, const ElfPet& empty) {
    int self_uses = 0;
    int foe_uses = 0;
    int deaths = 0;
    int sleep_hits = 0;
    int sleep_blocks = 0;
    int rescues = 0;
    ScenarioBattle battle({aishala, reserve, empty, empty, empty, empty},
                          {foe, empty, empty, empty, empty, empty});
    auto& ctx = battle.ctx();
    ctx.is_boss_challenge = test.boss;
    ctx.seed_rng(9124);
    battle.start();
    CHECK_EQ(battle.state(), kInput, test.name);
    const int skill_slot = test.wins_first ? kHigh : kLow;
    const int pp = ctx.getPet(kSelf).skills[skill_slot].pp;
    REQUIRE(pp > 0);
    ctx.getPet(kSelf).hp() = 1;
    const int own_anomaly = test.start_burn ? static_cast<int>(AbnormalStatusId::Burn) : kSleep;
    REQUIRE(try_apply_anomaly(&ctx, kSelf, own_anomaly, 3, kFoe));
    ctx.event_center_.register_watcher(
        EventType::EVENT_SKILL_USED, kFoe, ctx.roundCount, 0, false,
        [&](BattleContext*, const BattleEvent& ev) {
            if (ev.actor == kSelf) {
                ++self_uses;
            } else if (ev.actor == kFoe && ev.skill_id == kRed) {
                ++foe_uses;
            }
        }, WatcherScope::TEAM);
    // 用对方所属的 cleanup 观察者取证：它连特殊死亡与我方亡语受压制时也能看见。
    ctx.event_center_.register_death_cleanup_watcher(
        kFoe, ctx.roundCount, 0, false,
        [&](BattleContext* wctx, const BattleEvent& ev) {
            if (ev.target != kSelf || ev.slot != kFront) {
                return;
            }
            ++deaths;
            CHECK_EQ(ev.actor, test.start_burn ? kSelf : kFoe, test.name);
            CHECK_EQ(ev.cause, static_cast<int>(DefeatCause::DAMAGE), test.name);
            CHECK_EQ(ev.defeat_reactions,
                     test.lethal == Lethal::Cleanup ? Policy::CleanupOnly : Policy::Normal,
                     test.name);
            CHECK(wctx->pet_death_notified[kSelf][kFront], "只观察正式死亡");
        }, WatcherScope::TEAM);
    const auto count_sleep = [&](BattleContext*, const BattleEvent& ev) {
        if (ev.target == kFoe && ev.amount == kSleep) {
            CHECK_EQ(deaths, 1, "对手睡眠尝试晚于正式死亡");
            if (ev.type == EventType::EVENT_ANOMALY_APPLIED) {
                ++sleep_hits;
            } else {
                ++sleep_blocks;
            }
        }
    };
    for (const auto type : {EventType::EVENT_ANOMALY_APPLIED, EventType::EVENT_ANOMALY_IMMUNED}) {
        ctx.event_center_.register_watcher(type, kFoe, ctx.roundCount, 0, false,
                                          count_sleep, WatcherScope::TEAM);
    }

    battle.submit_operation(kSelf, Action::SELECT_SKILL, skill_slot);
    ctx.debug_step_mode = true;
    battle.submit_operation(kFoe, Action::SELECT_SKILL, 0);
    ctx.debug_step_mode = false;
    step_to(battle, State::BATTLE_FIRST_MOVE_RIGHT);  // 已跑完 ROUND_START / 常之劫。
    CHECK(!ctx.has_active_abnormal_status(kFoe, kSleep), "常之劫没有提前让对手睡眠");
    // 等常之劫判定之后才挂正强化；同时挂负等级，防测试把清所有等级当成消强。
    CHECK_EQ(stat_change(&ctx, kFoe, kAtk, 2), StatChangeResult::SUCCESS, test.name);
    CHECK_EQ(stat_change(&ctx, kFoe, kDef, -1), StatChangeResult::SUCCESS, test.name);
    grant_breakable_window(ctx);
    if (test.break_guard) {
        ctx.grant_immunity(kFoe, ImmunityType::BREAK, coverage_all());
    }
    if (test.boost_guard) {
        ctx.grant_immunity(kFoe, ImmunityType::STAT_CLEAR, coverage_all());
    }
    if (test.sleep_guard) {
        ctx.grant_immunity(kFoe, ImmunityType::ANOMALY, coverage_all(), std::uint64_t{1} << kSleep);
    }

    battle.step();  // 真实技能先制 + 速度定先手，不改先手权或 ws。
    CHECK_EQ(battle.state(), State::BATTLE_FIRST_ACTION_START, test.name);
    CHECK_EQ(ctx.preemptive_right, test.wins_first ? PreemptiveRight::SEER_ROBOT_1
                                                   : PreemptiveRight::SEER_ROBOT_2, test.name);
    CHECK(ctx.has_active_abnormal_status(kSelf, own_anomaly), "比较先手权时异常仍在");
    check_armed_display(battle, false);
    battle.step();
    const bool armed = test.wins_first && !test.boss;
    check_armed_display(battle, armed);
    if (test.wins_first) {
        CHECK_EQ(battle.state(), State::BATTLE_FIRST_EXTRA_ACTION, "被控或已归零，不进入先手技能流程");
    }
    CHECK_EQ(ctx.getPet(kSelf).skills[skill_slot].pp, pp, "武装不消耗技能 PP");
    if (test.invalidate_after_arm) {
        // Reuse the production stage invalidation primitive. Keep the same slot
        // number so the test does not pass by relying on the slot alone.
        const int epoch = ctx.watcher_valid_id[kSelf];
        ctx.invalidate_on_stage_effects(kSelf);
        CHECK_EQ(ctx.on_stage[kSelf], kFront, "slot number was not changed by the fixture");
        CHECK(ctx.watcher_valid_id[kSelf] != epoch, "the former stage is invalidated");
        // Match perform_switch's departing-pet cleanup without changing the bench index.
        ctx.getPet(kSelf).on_stage_storage.clear();
        check_armed_display(battle, false);
    }
    if (test.lethal == Lethal::Suppressed) {
        ctx.set_defeat_effects_suppressed(kSelf, true);
    }
    if (test.lethal == Lethal::Saved) {
        DeathInterceptor save;
        save.owner = kSelf;
        save.fn = [&](BattleContext* wctx, int side, int slot, int, DefeatCause cause) {
            if (side != kSelf || slot != kFront || cause != DefeatCause::DAMAGE) {
                return false;
            }
            ++rescues;
            return revive_pet(wctx, side, slot, 1) == 1;
        };
        register_death_interceptor(&ctx, save);
    }

    const auto red_state = test.wins_first ? State::BATTLE_SECOND_ATTACK_DAMAGE
                                          : State::BATTLE_FIRST_ATTACK_DAMAGE;
    const auto death_state = test.wins_first && !test.start_burn ? State::BATTLE_SECOND_MOVER_DEATH
                                                                 : State::BATTLE_FIRST_MOVER_DEATH;
    if (test.start_burn) {
        CHECK_EQ(foe_uses, 0, "行动开始烧伤归零发生在对手用招之前");
    } else {
        step_to(battle, red_state);
        battle.step();
        CHECK(ctx.resolvedDamage.isRed && ctx.resolvedDamage.final > 0, "对手的真实红伤命中");
        CHECK_EQ(foe_uses, 1, test.name);
    }
    CHECK_EQ(ctx.getPet(kSelf).hp(), 0, "真实伤害归零，不写 hp=0 充当普通死亡");
    // DAMAGE 的正式裁决在死亡节点；0 体力本身不能触发亡语。
    CHECK_EQ(deaths, 0, test.name);
    CHECK(!ctx.pet_death_notified[kSelf][kFront], test.name);
    CHECK_EQ(ctx.ability_levels[kFoe][kAtk], 2, test.name);
    CHECK(ctx.has_round_effects(kFoe), test.name);
    CHECK(!ctx.has_active_abnormal_status(kFoe, kSleep), test.name);
    step_to(battle, death_state);
    if (test.lethal == Lethal::Cleanup) {
        // 红伤与时点不改，只把正常击败改走 R12 CleanupOnly 通道。
        CHECK_EQ(defeat_pet(&ctx, kSelf, kFront, kFoe, DefeatCause::DAMAGE, Policy::CleanupOnly),
                 DefeatResult::DEFEATED, test.name);
    }
    battle.step();

    const bool saved = test.lethal == Lethal::Saved;
    const bool reacts = armed && !test.invalidate_after_arm && test.lethal == Lethal::Normal;
    const bool broken = reacts && !test.break_guard;
    const bool cleared = reacts && !test.boost_guard;
    const bool sleep_attempted = broken || cleared;
    const bool slept = sleep_attempted && !test.sleep_guard;
    CHECK_EQ(rescues, saved ? 1 : 0, test.name);
    CHECK_EQ(deaths, saved ? 0 : 1, test.name);
    CHECK_EQ(ctx.pet_death_notified[kSelf][kFront], !saved, test.name);
    CHECK_EQ(ctx.getPet(kSelf).hp(), saved ? 1 : 0, test.name);
    CHECK_EQ(ctx.has_round_effects(kFoe), !broken, test.name);
    CHECK_EQ(ctx.ability_levels[kFoe][kAtk], cleared ? 0 : 2, test.name);
    CHECK_EQ(ctx.ability_levels[kFoe][kDef], -1, "消强不清除负等级");
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kSleep), slept, test.name);
    CHECK_EQ(sleep_hits, slept ? 1 : 0, test.name);
    CHECK_EQ(sleep_blocks, sleep_attempted && test.sleep_guard ? 1 : 0, test.name);
    if (slept) {
        CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kSleep),
                 ctx.roundCount + random_anomaly_duration(), "按默认持续时间施加睡眠 8");
    }
    CHECK_EQ(self_uses, 0, "艾夏拉整轮未发出技能使用事件");
    CHECK_EQ(ctx.getPet(kSelf).skills[skill_slot].pp, pp, "艾夏拉所选技能 PP 未变");
    battle.drive();
    CHECK_EQ(battle.state(), saved ? kInput : State::CHOOSE_AFTER_DEATH, test.name);
    CHECK_EQ(deaths, saved ? 0 : 1, "死亡对账不会重复投递");
    if (saved) check_armed_display(battle, false);  // 新一轮不继承旧窗口。
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto aishala = load_pet(kAishala, {32336, 32339, 26274, 26275, 32341}, 100);
    // 技能内容从 DB 读取，不覆盖自身先制、威力或命中；调试装配只放宽普通陪练的可学性。
    const auto foe = load_pet(6, {kRed, 10004, 20010, 10018, 10024}, 400, /*trust_bar=*/true);
    const auto reserve = load_pet(6, {10046, 10004, 20010, 10018, 10024}, 400);
    const auto empty = PetFactory::create_empty_pet();
    CHECK_EQ(aishala.soulMark.id, kMark, "真实 DB 默认装配 1249");
    CHECK_EQ(aishala.soulMark.monster_id, kAishala, "真实魂印绑定艾夏拉");
    CHECK_EQ(foe.soulMark.id, 0, "无魂印对手");

    const Case cases[] = {
        {.name = "先手被控被击败，两项均成功"},
        {.name = "只改所选技能，输先手不武装", .wins_first = false},
        {.name = "仅消强成功仍睡", .break_guard = true},
        {.name = "仅断回合成功仍睡", .boost_guard = true},
        {.name = "两项均被免疫，不尝试睡", .break_guard = true, .boost_guard = true},
        {.name = "两项成功，但睡眠被免疫", .sleep_guard = true},
        {.name = "Boss 不武装", .boss = true},
        {.name = "红伤会致死，但被死亡拦截器救回", .lethal = Lethal::Saved},
        {.name = "CleanupOnly 不投递亡语", .lethal = Lethal::Cleanup},
        {.name = "普通击败但自身亡语被压制", .lethal = Lethal::Suppressed},
        {.name = "先手行动开始烧伤致死，未用招仍触发", .start_burn = true},
        {.name = "同槽的新登场世代不继承旧武装", .invalidate_after_arm = true},
    };
    for (const auto& test : cases) {
        run_case(test, aishala, foe, reserve, empty);
    }
}
