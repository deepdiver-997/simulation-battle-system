// 529：真实技能载体、命中执行门、红伤前交换及决策点克隆。
// 数据：effect_info 529 与 moves 32339/22678/28087，https://github.com/SeerAPI/seer-unity-assets
// 下取整与活体保 1 是本地 HP 离散化口径，不是官方对拍结论。
#include <algorithm>
#include <array>
#include <vector>

#include <entities/pet_factory.h>
#include <fsm/local_battle_control.h>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using Action = BattleFsm::ActionType;
using scenario::ScenarioBattle;
using Party = std::array<ElfPet, 6>;
constexpr int kSwap = 529;
constexpr int kProbe = 9126;
constexpr int kLeftMax = 503;
constexpr int kRightMax = 701;
constexpr int kLeftOld = 137;
constexpr int kRightOld = 280;
constexpr int kLeftNew = 200;
constexpr int kRightNew = 190;

enum class Use { Landed, Miss, Sealed, EffectsOnly };

ElfPet load(int id, std::array<int, 5> moves, int hp_max, int hp, int speed = 320,
            const std::vector<int>& disabled = {}) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = moves;
    request.numerical_base = {110, 110, 300, 300, speed, hp_max};
    request.disabled_effects.skill_effects = disabled;
    auto pet = PetFactory::create_pet(request);
    pet.hp() = hp;
    scenario::set_crit_sixteenths(pet, 0);
    return pet;
}

Party party(const ElfPet& p) {
    const auto empty = PetFactory::create_empty_pet();
    return {p, empty, empty, empty, empty, empty};
}

void step_to(ScenarioBattle& battle, State state) {
    for (int i = 0; i < 64 && battle.state() != state && !battle.ctx().need_input() &&
                    battle.state() != State::FINISHED; ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), state, "real FSM reached the requested anchor");
}

void check_hp(BattleContext& ctx, int left, int right) {
    CHECK_EQ(ctx.getPet(0).hp(), left, "left side uses the other side's old ratio");
    CHECK_EQ(ctx.getPet(1).hp(), right, "right side uses the other side's old ratio");
}

int red_count(const std::vector<BattleEvent>& events) {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == static_cast<int>(DamageKind::NORMAL);
    }));
}

void run_move(const ElfPet& caster, const ElfPet& foe, bool attack, Use use) {
    ScenarioBattle battle(party(caster), party(foe));
    auto& ctx = battle.ctx();
    std::vector<BattleEvent> events;
    ctx.event_center_.set_delivery_sink(&events);
    ctx.seed_rng(kProbe);
    battle.start();
    auto& move = ctx.getPet(0).skills[0];
    CHECK_EQ(move.id, attack ? 32339 : 22678, "the executing slot is a real 529 carrier");
    REQUIRE(move.rawEffectRecords().size() == 1);
    CHECK_EQ(move.rawEffectRecords().front().effect_id, kSwap, "the carrier owns effect 529");
    CHECK(move.rawEffectRecords().front().args.empty(), "529 consumes no configured arguments");
    CHECK_EQ(move.type, attack ? SkillType::Physical : SkillType::Attribute, "real skill category");

    ctx.getPet(0).hp() = kLeftOld;
    ctx.getPet(1).hp() = kRightOld;
    move.must_hit = use != Use::Miss;
    if (use == Use::Miss) move.accuracy = 0;
    if (use == Use::Sealed) {
        REQUIRE(seal_skill(&ctx, 1, 0, kProbe, !attack, attack, 1) > 0);
    }
    if (use == Use::EffectsOnly) {
        REQUIRE(attack);
        hit_effect_invalid(&ctx, 1, HitInvalidMode::kEffectsOnly, 1, false);
    }
    const int recovery_block = ctx.rule_center_.grant_heal_block_all(0, ctx.on_stage[0], kProbe, 2, ctx.roundCount);
    REQUIRE(recovery_block > 0);

    battle.submit_operation(0, Action::SELECT_SKILL, 0);
    ctx.debug_step_mode = true;
    battle.submit_operation(1, Action::NONE, -1);
    ctx.debug_step_mode = false;
    step_to(battle, State::BATTLE_FIRST_SKILL_EFFECT);
    check_hp(ctx, kLeftOld, kRightOld);
    CHECK(ctx.is_heal_blocked_all(0, ctx.on_stage[0]), "hard recovery block is still active");
    CHECK_EQ(ctx.ws.skill_exec_result[0], use == Use::Miss || use == Use::Sealed
                 ? SkillExecResult::SKILL_INVALID : SkillExecResult::HIT, "real skill execution outcome");
    CHECK_EQ(ctx.ws.hit_invalid_detected[0], use == Use::EffectsOnly, "effects-only failure is not a miss");

    events.clear();
    battle.step();
    CHECK_EQ(battle.state(), State::BATTLE_FIRST_ATTACK_DAMAGE, "swap is resolved before the red step");
    const bool applies = use == Use::Landed;
    check_hp(ctx, applies ? kLeftNew : kLeftOld, applies ? kRightNew : kRightOld);
    CHECK(std::none_of(events.begin(), events.end(), [](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED || e.type == EventType::EVENT_TAKE_DAMAGE ||
               e.type == EventType::EVENT_HP_EXHAUSTED;
    }), "assignment did not emit healing, damage or exhaustion");

    if (use == Use::EffectsOnly) {
        // Some forms of hit invalidation filter before calling the plugin. Probe the
        // audited handler too, so its own valid-hit guard is not silently removed.
        const auto native = EffectFactory::getInstance().getEffect(kSwap);
        REQUIRE(native.logic);
        native.logic(&ctx, EffectArgs({0, 1}));
        check_hp(ctx, kLeftOld, kRightOld);
    }
    events.clear();
    battle.step();
    const bool lands_red = attack && (applies || use == Use::EffectsOnly);
    CHECK_EQ(red_count(events), lands_red ? 1 : 0, "only a valid attacking path adds actual red");
    if (!lands_red) check_hp(ctx, applies ? kLeftNew : kLeftOld, applies ? kRightNew : kRightOld);
}

void check_mixed_slice() {
    const auto pet = load(4421, {28087, 10429, 11531, 20928, 10074}, kLeftMax, kLeftOld);
    const auto& skill = pet.skills[0];
    CHECK_EQ(skill.id, 28087, "real mixed carrier");
    REQUIRE(skill.rawEffectRecords().size() == 2);
    CHECK_EQ(skill.rawEffectRecords()[0].effect_id, kSwap, "529 is the earlier node");
    CHECK(skill.rawEffectRecords()[0].args.empty(), "529 is zero-width");
    CHECK_EQ(skill.rawEffectRecords()[1].effect_id, 924, "924 is the sibling node");
    CHECK(skill.rawEffectRecords()[1].args == std::vector<int>({2, 3}), "529 does not consume 924's fields");
}

void check_cloned_move(const ElfPet& caster, const ElfPet& foe) {
    REQUIRE(caster.soulMark.id == 0 && foe.soulMark.id == 0);
    LocalBattleControl control;
    const auto main = control.start({SeerRobot(party(caster)), SeerRobot(party(foe))}, kProbe);
    CHECK(main, main.error);
    REQUIRE(control.context(main.id));
    const auto fork = control.clone(main.id);
    CHECK(fork, fork.error);
    const auto submit = [&](LocalBattleControl::Id id, int side, BattleCloneAction action) {
        const auto result = control.submit(id, side, action);
        CHECK(result.primary, result.primary.error);
    };
    submit(fork.id, 0, BattleCloneAction::SelectSkill);
    submit(fork.id, 1, BattleCloneAction::Skip);
    const auto fork_view = control.inspect(fork.id);
    const auto main_view = control.inspect(main.id);
    REQUIRE(fork_view && main_view);
    CHECK_EQ(fork_view->active_hp[0], kLeftNew, "the audited native node runs on the fork");
    CHECK_EQ(fork_view->active_hp[1], kRightNew, "the fork uses its own old target HP");
    CHECK_EQ(main_view->active_hp[0], kLeftOld, "the source side stays unchanged");
    CHECK_EQ(main_view->active_hp[1], kRightOld, "the target in the source also stays unchanged");
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto native = EffectFactory::getInstance().getEffect(kSwap);
    CHECK(EffectFactory::is_clone_audited(native), "529 is registered as its audited native implementation");
    const auto aishala = load(3673, {32339, 10467, 10538, 26274, 32341}, kLeftMax, kLeftOld);
    CHECK_EQ(aishala.soulMark.id, 1249, "physical case uses the intact real Aishala");
    const auto claude = load(2033, {22678, 10429, 11531, 14925, 10074}, kLeftMax, kLeftOld,
                             320, {9});  // Keep the clone fixture free of unrelated native effects.
    const auto foe = load(6, {10004, 10027, 10018, 10024, 10046}, kRightMax, kRightOld, 100);
    for (auto use : {Use::Landed, Use::Miss, Use::Sealed, Use::EffectsOnly}) run_move(aishala, foe, true, use);
    for (auto use : {Use::Landed, Use::Sealed}) run_move(claude, foe, false, use);
    check_mixed_slice();
    check_cloned_move(claude, foe);
}
