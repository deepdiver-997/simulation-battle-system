// R12 / 1249 艾夏拉：只覆盖常之劫和常之罚，不触发死亡段。
// 口径：effect_icon 959 / pet 3673，https://github.com/SeerAPI/seer-unity-assets
// MOVE_RIGHT 两边技能均自带 +1，慢方艾夏拉只有拿到额外普通先制才能翻盘。
// 红伤采同一发的管线读点与实际扣血；32339 只作红伤载体，不断言 529 的命中副作用。
#include <algorithm>
#include <array>
#include <mutex>
#include <string>
#include <vector>

#include <entities/pet_factory.h>
#include <fsm/battle_clone.h>
#include <nlohmann/json.hpp>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;
using Party = std::array<ElfPet, 6>;
using Events = std::vector<BattleEvent>;
constexpr int kAishala = 3673;
constexpr int kSoul = 1249;
constexpr int kPending = 124901;
constexpr int kProbe = 9125;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kSleep = static_cast<int>(AbnormalStatusId::Sleep);
constexpr int kDefense = 2;
constexpr int kSpDefense = 3;
constexpr int kPriorityAttack = 0;
constexpr int kPlainAttack = 1;
constexpr State kInput = State::OPERATION_CHOOSE_SKILL_MEDICAMENT;

ElfPet load_pet(int id, std::array<int, 5> skills, int speed) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = skills;
    request.numerical_base = {1000, 1000, 500, 500, speed, 10000};
    auto pet = PetFactory::create_pet(request);
    scenario::set_crit_sixteenths(pet, 0);
    // Deterministic hits without changing the loaded power, element, effects or priority.
    pet.skills[kPriorityAttack].must_hit = 1;
    pet.skills[kPlainAttack].must_hit = 1;
    return pet;
}

Party party(const ElfPet& front) {
    const auto empty = PetFactory::create_empty_pet();
    return {front, empty, empty, empty, empty, empty};
}

void step_to(ScenarioBattle& battle, State target) {
    for (int i = 0; i < 80 && battle.state() != target && !battle.ctx().need_input() &&
                        battle.state() != State::FINISHED; ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), target, "reached the requested real FSM state");
}

void submit_to_round_start(ScenarioBattle& battle, int owner_slot = kPriorityAttack,
                           int foe_slot = kPriorityAttack) {
    CHECK_EQ(battle.state(), kInput, "begin at a real round decision");
    const auto action = [](int slot) { return slot < 0 ? Action::NONE : Action::SELECT_SKILL; };
    battle.submit_operation(kOwner, action(owner_slot), owner_slot);
    battle.ctx().debug_step_mode = true;
    battle.submit_operation(kFoe, action(foe_slot), foe_slot);
    battle.ctx().debug_step_mode = false;
    step_to(battle, State::BATTLE_ROUND_START);
}

void give_immunity(BattleContext& ctx, ImmunityType type) {
    ctx.grant_immunity(kFoe, type, coverage_all(), /*anomaly_mask=*/0, 1, kProbe,
                       /*soul_immunity=*/false, EffectScope::ON_STAGE, 0, kProbe);
}

bool pending_is_displayed(const ScenarioBattle& battle) {
    const auto full = nlohmann::json::parse(battle.dump());
    const auto& entries = full.at("storage").at("pets");
    return std::any_of(entries.begin(), entries.end(), [](const auto& e) {
        return e.at("key") == kPending && e.at("robot") == kOwner && e.at("slot") == 0 &&
               e.at("container") == "onStage" && e.value("registered", true) &&
               e.contains("name") && e.at("value") != "?";
    });
}

void check_priority(const BattleContext& ctx, int owner_level, int foe_level, bool owner_first) {
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], owner_level, "exact ordinary priority after FMR reset");
    CHECK_EQ(ctx.ws.preemptive_level[kFoe], foe_level, "opponent retains the selected move's priority");
    CHECK_EQ(ctx.ws.guaranteed_first[kOwner], 0, "no guaranteed-first substitution");
    CHECK_EQ(ctx.preemptive_right, owner_first ? PreemptiveRight::SEER_ROBOT_1
                                               : PreemptiveRight::SEER_ROBOT_2,
             "real comparison chooses the expected first mover");
}

void round_start_case(const ElfPet& owner, const ElfPet& foe, int boost, int drop,
                      bool purge_immune = false, bool sleep_immune = false, bool boss = false) {
    Events events;
    ScenarioBattle battle(party(owner), party(foe));
    auto& ctx = battle.ctx();
    ctx.is_boss_challenge = boss;
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    if (boost) REQUIRE(stat_change(&ctx, kFoe, kDefense, boost) == StatChangeResult::SUCCESS);
    if (drop) REQUIRE(stat_change(&ctx, kFoe, kSpDefense, drop) == StatChangeResult::SUCCESS);
    if (purge_immune) give_immunity(ctx, ImmunityType::STAT_CLEAR);
    if (sleep_immune) give_immunity(ctx, ImmunityType::ANOMALY);
    submit_to_round_start(battle);
    CHECK_EQ(ctx.ability_levels[kFoe][kDefense], boost, "nothing purged before ROUND_START");
    CHECK(!ctx.has_active_abnormal_status(kFoe, kSleep), "nothing slept before ROUND_START");
    events.clear();
    battle.step();
    CHECK_EQ(battle.state(), State::BATTLE_FIRST_MOVE_RIGHT, "observe before FMR moves or wakes anyone");

    const bool cleared = !boss && boost > 0 && !purge_immune;
    const bool sleeps = cleared && !sleep_immune;
    const bool bonus = !boss && boost == 0;
    CHECK_EQ(ctx.ability_levels[kFoe][kDefense], cleared ? 0 : boost, "only a legal purge clears the positive level");
    CHECK_EQ(ctx.ability_levels[kFoe][kSpDefense], drop, "negative levels neither trigger nor get purged");
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kSleep), sleeps, "sleep requires successful purge and no anomaly immunity");
    if (sleeps) {
        CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kSleep) - ctx.roundCount,
                 random_anomaly_duration(), "normal sleep uses the mechanism's default duration");
    }
    const auto lost = std::find_if(events.begin(), events.end(), [](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe;
    });
    const auto slept = std::find_if(events.begin(), events.end(), [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.amount == kSleep &&
               e.actor == kOwner && e.target == kFoe;
    });
    CHECK_EQ(lost != events.end(), cleared, "real positive-stat clear event");
    CHECK_EQ(slept != events.end(), sleeps, "real owner-attributed sleep event");
    if (sleeps) CHECK(lost < slept, "clearing precedes the sleep application");
    if (bonus) CHECK(pending_is_displayed(battle), "same-round pending key is registered on the active pet");
    battle.step();
    check_priority(ctx, bonus ? 2 : 1, 1, bonus);
    battle.drive();
    CHECK_EQ(battle.state(), kInput, "the round ends without deaths");

    if (bonus && drop == 0) {
        // The real 32339 carrier has only one PP. Refill that slot so the next
        // selection tests a missing priority bonus, not a rejected input.
        REQUIRE(pp_restore_slot(&ctx, kOwner, ctx.on_stage[kOwner], kPriorityAttack) > 0);
        REQUIRE(stat_change(&ctx, kFoe, kDefense, 1) == StatChangeResult::SUCCESS);
        give_immunity(ctx, ImmunityType::STAT_CLEAR);
        submit_to_round_start(battle);
        battle.step();
        battle.step();
        check_priority(ctx, 1, 1, false);  // No stale +1 in the next round's other branch.
    }
}

struct RedReadings {
    int base = 0;
    int after_amp = 0;
    int before_reduce = 0;
    int after_reduce = 0;
};

void check_red(ScenarioBattle& battle, RedReadings& red, bool first, int actor,
               bool amplified, bool halved) {
    auto& ctx = battle.ctx();
    const int target = 1 - actor;
    constexpr int kStackAmp = 20;
    constexpr int kShield = 17;
    step_to(battle, first ? State::BATTLE_FIRST_ATTACK_DAMAGE : State::BATTLE_SECOND_ATTACK_DAMAGE);
    if (actor == kOwner) ctx.ws.damage_add_pct[kOwner] += kStackAmp;
    red = {};
    battle.pet(target).shield_bank_.add(0, kShield, kProbe, 0);
    const int hp_before = battle.pet(target).hp();
    battle.step();
    REQUIRE(red.base > kShield * 2);
    const int pct = (actor == kOwner ? kStackAmp : 0) + (amplified ? 50 : 0);
    const int amped = red.base * (100 + pct) / 100;
    CHECK_EQ(red.base, ctx.ws.raw_attack_damage[actor], "use this hit's actual formula roll as the reference");
    CHECK_EQ(red.after_amp, amped, "+50 stacks additively in ordinary AMP, not AMP_EXTRA");
    CHECK_EQ(red.before_reduce, amped, "no reduction before REDUCE_PCT");
    const int reduced = halved ? amped / 2 : amped;
    CHECK_EQ(red.after_reduce, reduced, "half in REDUCE_PCT, before FLOOR and shield");
    CHECK_EQ(hp_before - battle.pet(target).hp(), reduced - kShield, "actual red is reduced before shield absorption");
    CHECK_EQ(battle.pet(target).shield_bank_.quantity_of(kProbe), 0, "the red hit consumed the shield");
}

void check_non_red(ScenarioBattle& battle, int actor) {
    auto& ctx = battle.ctx();
    const int target = 1 - actor;
    const int hp = battle.pet(target).hp();
    (void)deal_pink_damage(&ctx, target, 71, DamageKind::FIXED, actor);
    CHECK_EQ(hp - battle.pet(target).hp(), 71, "fixed pink bypasses both halves of 常之罚");
    (void)deal_pink_damage(&ctx, target, 83, DamageKind::PERCENT_VALUE, actor);
    CHECK_EQ(hp - battle.pet(target).hp(), 154, "percent pink is also unchanged");
    (void)deal_true_damage(&ctx, target, 97, actor);
    CHECK_EQ(hp - battle.pet(target).hp(), 251, "true is unchanged");
}

constexpr int suppression(DamageEffectCategory category) {
    return 1 << static_cast<int>(category);
}

void damage_case(const ElfPet& owner, const ElfPet& foe, bool owner_first, bool boss = false,
                 int damage_mask = 0, bool owner_waits = false) {
    RedReadings red;
    ScenarioBattle battle(party(owner), party(foe));
    auto& ctx = battle.ctx();
    ctx.is_boss_challenge = boss;
    battle.start();
    battle.pet(kOwner).damage_suppress_mask = damage_mask;
    // A protected positive level disables the +1 branch without sleeping the foe.
    // Changing just the selected foe move gives either owner without editing speed or rights.
    REQUIRE(stat_change(&ctx, kFoe, kDefense, 1) == StatChangeResult::SUCCESS);
    give_immunity(ctx, ImmunityType::STAT_CLEAR);
    const auto watch = [&](DamagePhase phase, int RedReadings::*field) {
        // AMP is complete by AMP_EXTRA, and REDUCE_PCT by FLOOR. Use AMP-category
        // read-only probes so the test's BLOCK/DETECT and MITIGATE masks don't hide them.
        ctx.register_damage_effect(phase, kFoe, DamageEffectCategory::AMP,
            [&red, field](BattleContext* c, int) { red.*field = c->resolvedDamage.final; });
    };
    watch(DamagePhase::GUARD_DETECT, &RedReadings::base);
    watch(DamagePhase::AMP_EXTRA, &RedReadings::after_amp);
    watch(DamagePhase::REDUCE_FLAT, &RedReadings::before_reduce);
    watch(DamagePhase::FLOOR, &RedReadings::after_reduce);

    submit_to_round_start(battle, owner_waits ? -1 : kPriorityAttack,
                          owner_first ? kPlainAttack : kPriorityAttack);
    battle.step();
    battle.step();
    check_priority(ctx, owner_waits ? 0 : 1, owner_first ? 0 : 1, owner_first);
    step_to(battle, State::BATTLE_FIRST_ATTACK_DAMAGE);
    check_non_red(battle, owner_first ? kOwner : kFoe);
    const bool halve = !boss && !owner_first && !(damage_mask & suppression(DamageEffectCategory::MITIGATE));
    check_red(battle, red, true, owner_first ? kOwner : kFoe, !boss && owner_first, halve);
    if (!owner_waits) {
        check_red(battle, red, false, owner_first ? kFoe : kOwner, false, false);
    }
    battle.drive();
    CHECK_EQ(battle.state(), kInput, "damage fixtures remain nonlethal");
}

void no_skill_gate(ElfPet owner, const ElfPet& foe, bool owner_first) {
    // With no selected skills and the purge branch blocked, actual speed decides.
    if (owner_first) owner.numericalProperties[NumericalPropertyIndex::SPEED] = 900;
    ScenarioBattle battle(party(owner), party(foe));
    auto& ctx = battle.ctx();
    battle.start();
    REQUIRE(stat_change(&ctx, kFoe, kDefense, 1) == StatChangeResult::SUCCESS);
    give_immunity(ctx, ImmunityType::STAT_CLEAR);
    submit_to_round_start(battle, -1, -1);
    battle.step();
    battle.step();
    check_priority(ctx, 0, 0, owner_first);
    battle.step();  // Let the first mover's ACTION_START run too.
    // NONE cannot produce a real attack. Feed a normal red probe to the real
    // pipeline to distinguish a missing SELECT_SKILL guard from no attack at all.
    auto& d = ctx.resolvedDamage;
    d = {};
    d.attackerId = owner_first ? kOwner : kFoe;
    d.defenderId = 1 - d.attackerId;
    d.isRed = true;
    d.base = d.afterAdd = d.afterMul = d.final = 200;
    ctx.damage_pipeline_.run(&ctx, d.attackerId, d.defenderId);
    CHECK_EQ(d.final, 200, "first right alone cannot enable AMP or MITIGATE without a selected skill");
}

void clone_rejects_unverified_soul(const ElfPet& owner, const ElfPet& foe) {
    struct Control final : scenario::StubControlBlock, BattleCloneControl {
        bool clone_source_certified(const BattleContext& ctx, const BattleFsm& fsm) const noexcept override {
            return &ctx == source && &fsm == driver && ctx.control_block_ == this && ctx.m_fsm == &fsm;
        }
        const BattleContext* source = nullptr;
        const BattleFsm* driver = nullptr;
    } control;
    SeerRobot robots[] = {SeerRobot(party(owner)), SeerRobot(party(foe))};
    BattleContext ctx(&control, robots, false, 9125u);
    BattleFsm fsm(false);
    control.source = &ctx;
    control.driver = &fsm;
    fsm.run(&ctx);
    CHECK_EQ(ctx.currentState, kInput, "certified clone source is at its decision boundary");
    CHECK(ctx.need_input(), "clone source is paused at input");
    CHECK(owner.soulMark.has_program_ && owner.soulMark.program_.size() > 1, "loaded multi-node soul");
    CHECK(!owner.soulMark.is_clone_audited(kAishala), "multi-node soul has no copy admission");
    std::string error;
    std::lock_guard<std::mutex> lock(ctx.run_mutex);
    CHECK(!BattleClone::owned_at_decision(ctx, error) &&
              error.find("pet 0:0 has unverified soul mark") != std::string::npos,
          "fork rejects the actual unverified soul, not the source controller");
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto owner = load_pet(kAishala, {32339, 10467, 10538, 20168, 32341}, 300);
    const auto foe = load_pet(6, {10024, 10027, 10004, 20010, 10046}, 600);
    CHECK_EQ(owner.id, kAishala, "real Aishala fixture");
    CHECK_EQ(owner.soulMark.id, kSoul, "real soul mark loaded from the database");
    CHECK_EQ(owner.soulMark.monster_id, kAishala, "soul is tied to its DB host");
    CHECK_EQ(owner.skills[kPriorityAttack].id, 32339, "real red carrier");
    CHECK_EQ(foe.skills[kPriorityAttack].id, 10024, "real equal-priority opposing skill");
    CHECK_EQ(foe.skills[kPlainAttack].id, 10027, "real zero-priority opposing skill");

    round_start_case(owner, foe, 1, -2);
    round_start_case(owner, foe, 1, -2, true);
    round_start_case(owner, foe, 1, -2, false, true);
    round_start_case(owner, foe, 0, 0);
    round_start_case(owner, foe, 0, -2);
    round_start_case(owner, foe, 1, -2, false, false, true);
    round_start_case(owner, foe, 0, -2, false, false, true);

    damage_case(owner, foe, true);
    damage_case(owner, foe, false);
    damage_case(owner, foe, false, false,
                suppression(DamageEffectCategory::BLOCK) | suppression(DamageEffectCategory::DETECT));
    damage_case(owner, foe, false, false, suppression(DamageEffectCategory::MITIGATE));
    damage_case(owner, foe, false, false, 0, true);  // defender need not select a skill
    damage_case(owner, foe, true, true);
    damage_case(owner, foe, false, true);
    no_skill_gate(owner, foe, true);
    no_skill_gate(owner, foe, false);
    clone_rejects_unverified_soul(owner, foe);
}
