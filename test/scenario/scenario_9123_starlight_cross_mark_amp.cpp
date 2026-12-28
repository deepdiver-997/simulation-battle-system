// R13 / 2178–2180. DB moves, learnsets and effect_info from
// https://github.com/SeerAPI/seer-unity-assets
// A real entry mark survives the caster's switch. Compare current HP at the
// carrier's action and check the single NORMAL event before AFTER_ACTION.
// The mark's pink and true follow-ups make total HP loss unsuitable here.
#include <array>
#include <vector>

#include <effects/effect.h>
#include <entities/pet_factory.h>
#include <primitives/battle_primitives.h>

#include "../../resources/starlight_mark_state.h"
#include "scenario_harness.h"

namespace {

using scenario::ScenarioBattle;
using starlight::Mark;
using Action = BattleFsm::ActionType;
using Party = std::array<ElfPet, 6>;
constexpr State kInput = State::OPERATION_CHOOSE_SKILL_MEDICAMENT;

struct Pet {
    int id;
    std::array<int, 5> moves;
};

constexpr Pet kLisa{4647, {10001, 20001, 10003, 28733, 37380}};
constexpr Pet kRuss{4648, {11011, 20010, 11008, 37387, 37381}};
constexpr Pet kApe{4649, {10086, 20001, 10412, 37391, 37382}};

struct Opening {
    Mark mark;
    Pet caster;
    Pet target;
};

// Slot zero on each target is a plain priority-zero attack.
constexpr Opening kFlora{Mark::Flora, kLisa, {6, {10004, 20010, 10018, 10024, 10046}}};
constexpr Opening kFire{Mark::Fire, kApe, {3, {10001, 20001, 10003, 10002, 20008}}};
constexpr Opening kSea{Mark::Sea, kRuss, {9, {10006, 20014, 10007, 10028, 10035}}};

struct Carrier {
    const Opening& opening;
    const Opening& wrong;
    Pet user;
    int slot;
    SkillType type;
    int effect;
    std::array<int, 3> siblings;
};

constexpr Carrier kCarriers[] = {
    {kFlora, kSea, kApe, 4, SkillType::Physical, 2178, {548, 427, 933}},
    {kFlora, kSea, kApe, 3, SkillType::Special, 2178, {657, 496, 60}},
    {kFire, kFlora, kRuss, 4, SkillType::Physical, 2179, {1172, 950, 1206}},
    {kSea, kFire, kLisa, 4, SkillType::Special, 2180, {1219, 444, 497}},
};

enum class Mode { Normal, Expired, Wrong, Miss, EffectsOnly, Stacked, Combo };

struct Trial {
    int actor;
    bool second;
    int hp;
    int target_hp;
    int expected_amp;
    Mode mode = Mode::Normal;
};

ElfPet load(Pet spec, int speed, int max_hp, const std::vector<int>& disabled = {}) {
    BattlePetMessage request;
    request.pet_id = spec.id;
    request.chosen_skills_id = spec.moves;
    request.numerical_base = {600, 600, 600, 600, speed, max_hp};
    request.disabled_effects.skill_effects = disabled;
    return PetFactory::create_pet(request);
}

ElfPet carrier_pet(const Carrier& row, const Trial& trial) {
    const bool combo = trial.mode == Mode::Combo;
    std::vector<int> disabled;
    for (int id : row.siblings) {
        if (!combo || id != 1172) disabled.push_back(id);
    }
    auto pet = load(row.user, trial.second ? 100 : 700, 10000, disabled);
    auto& move = pet.skills[row.slot];
    CHECK_EQ(move.id, row.user.moves[row.slot], "real carrier in its learned or fifth slot");
    CHECK_EQ(move.type, row.type, "DB attack category");
    const auto& records = move.rawEffectRecords();
    REQUIRE(records.size() == (combo ? 2U : 1U));
    if (combo) {
        CHECK_EQ(records.front().effect_id, 1172, "retain the actual combo sibling");
        CHECK_EQ(move.combo_min, 5, "1172 lower bound");
        CHECK_EQ(move.combo_max, 10, "1172 upper bound");
    }
    CHECK_EQ(records.back().effect_id, row.effect, "cross effect survives sibling filtering");
    CHECK(records.back().args == std::vector<int>{75}, "exact one-argument DB slice");
    REQUIRE(move.must_hit);
    if (trial.mode == Mode::Miss) {
        // Only the selected instance loses its inherent guarantee for this control.
        move.must_hit = false;
        move.accuracy = 0;
    }
    return pet;
}

void step_to(ScenarioBattle& battle, State state) {
    for (int i = 0; i < 80 && battle.state() != state && !battle.ctx().need_input()
                        && battle.state() != State::FINISHED; ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), state, "reached the carrier's action in the requested hand");
}

void check_marks(const BattleContext& ctx, int target, Mark mark, bool active,
                 bool extra_fire = false) {
    for (Mark candidate : {Mark::Flora, Mark::Fire, Mark::Sea}) {
        CHECK_EQ(starlight::has_mark(ctx, target, candidate),
                 (active && candidate == mark) || (extra_fire && candidate == Mark::Fire),
                 "bearer has the live opener mark and any pre-red Starfire from Infernape");
        CHECK(!starlight::has_mark(ctx, 1 - target, candidate), "attacker is unmarked");
    }
}

void run(const Carrier& row, Trial trial) {
    const int actor = trial.actor;
    const int target = 1 - actor;
    const auto& opening = trial.mode == Mode::Wrong ? row.wrong : row.opening;
    const auto empty = PetFactory::create_empty_pet();
    const Party team{load(opening.caster, 500, 10000), carrier_pet(row, trial),
                     empty, empty, empty, empty};
    const Party foe{load(opening.target, 400, 16000), empty, empty, empty, empty, empty};
    std::vector<BattleEvent> events;
    ScenarioBattle battle(actor == 0 ? team : foe, actor == 0 ? foe : team);
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    ctx.seed_rng(2178);
    battle.start();
    REQUIRE(battle.state() == kInput);
    CHECK_EQ(battle.pet(actor).soulMark.id, starlight::mark_id(opening.mark), "DB opener soul");
    CHECK_EQ(battle.pet(target).id, opening.target.id, "natural prey on stage");
    check_marks(ctx, target, opening.mark, true);
    for (int side : {0, 1}) {
        battle.submit_operation(side, side == actor ? Action::CHOOSE_PET : Action::NONE,
                                side == actor ? 1 : -1);
    }
    REQUIRE(battle.state() == kInput && ctx.roundCount == 1);
    CHECK_EQ(battle.pet(actor).id, row.user.id, "teammate replaced the opener");
    check_marks(ctx, target, opening.mark, true);
    if (trial.mode == Mode::Expired) {
        // Same bearer and matchup, beyond the three-round entry window.
        for (int i = 0; i < 2; ++i) {
            battle.submit_operation(0, Action::NONE, -1);
            battle.submit_operation(1, Action::NONE, -1);
            REQUIRE(battle.state() == kInput);
        }
        REQUIRE(ctx.roundCount == 3);
    }

    battle.submit_operation(0, Action::SELECT_SKILL, actor == 0 ? row.slot : 0);
    ctx.debug_step_mode = true;
    battle.submit_operation(1, Action::SELECT_SKILL, actor == 1 ? row.slot : 0);
    ctx.debug_step_mode = false;
    step_to(battle, trial.second ? State::BATTLE_SECOND_ACTION_START : State::BATTLE_FIRST_ACTION_START);
    CHECK_EQ(ctx.is_second_mover(actor), trial.second, "speed selected the intended hand");
    // Set both HP values after any earlier attack, before the carrier resolves.
    battle.pet(actor).hp() = trial.hp;
    battle.pet(target).hp() = trial.target_hp;
    const bool invalid = trial.mode == Mode::EffectsOnly;
    const bool miss = trial.mode == Mode::Miss;
    if (invalid) hit_effect_invalid(&ctx, target, HitInvalidMode::kEffectsOnly, 1, false);
    // Independent ordinary AMP fixture, as in scenario 4390. Both contributions
    // must be summed before the single integer truncation.
    if (trial.mode == Mode::Stacked) ctx.ws.damage_add_pct[actor] += 30;
    const State effect = trial.second ? State::BATTLE_SECOND_SKILL_EFFECT
                                      : State::BATTLE_FIRST_SKILL_EFFECT;
    const State damage = trial.second ? State::BATTLE_SECOND_ATTACK_DAMAGE
                                      : State::BATTLE_FIRST_ATTACK_DAMAGE;
    step_to(battle, effect);
    check_marks(ctx, target, opening.mark, trial.mode != Mode::Expired);
    step_to(battle, damage);
    check_marks(ctx, target, opening.mark, trial.mode != Mode::Expired, row.user.id == kApe.id);
    CHECK_EQ(ctx.executing_skill_slot(actor), row.slot, "actual executing slot");
    CHECK_EQ(ctx.ws.skill_type_view[actor], static_cast<int>(row.type), "actual attack path");
    CHECK_EQ(ctx.ws.skill_exec_result[actor], miss ? SkillExecResult::SKILL_INVALID : SkillExecResult::HIT,
             "effects-only invalidation preserves HIT");
    CHECK_EQ(ctx.ws.hit_invalid_detected[actor], invalid, "defender's invalidation was consumed");
    CHECK_EQ(ctx.ws.skill_resolution_flags[actor].allowAttackDamagePipeline, !miss,
             "only a miss skips the attack pipeline in these fixtures");
    CHECK_EQ(battle.pet(actor).hp(), trial.hp, "current attacking HP at settlement");
    CHECK_EQ(battle.pet(target).hp(), trial.target_hp, "current defending HP at settlement");

    events.clear();
    battle.step();
    const auto& snapshot = ctx.resolvedDamage;
    const int raw_red = ctx.ws.raw_attack_damage[actor];
    CHECK_EQ(snapshot.addPct, trial.expected_amp,
             "move " << row.user.moves[row.slot] << ", HP " << trial.hp << " vs " << trial.target_hp
                     << ", second=" << trial.second << ", mode=" << static_cast<int>(trial.mode));
    int normals = 0;
    for (const auto& event : events) {
        if (event.type != EventType::EVENT_TAKE_DAMAGE ||
            event.damage_kind != static_cast<int>(DamageKind::NORMAL)) continue;
        ++normals;
        CHECK_EQ(event.state, static_cast<int>(damage), "red landed during this damage step");
        CHECK_EQ(event.actor, actor, "red belongs to the carrier");
        CHECK_EQ(event.target, target, "red landed on the original bearer");
        CHECK_EQ(event.amount, raw_red * (100 + trial.expected_amp) / 100, "one additive calculation");
        CHECK_EQ(event.amount, snapshot.final, "resolved red reached the unshielded target");
    }
    CHECK_EQ(normals, miss ? 0 : 1, "at most one aggregate NORMAL event");
    if (miss) {
        CHECK_EQ(raw_red, 0, "no formula damage on miss");
        CHECK_EQ(ctx.ws.damage_add_pct[actor], 0, "miss left no ordinary AMP behind");
        return;
    }
    REQUIRE(raw_red > 0 && snapshot.base == raw_red && snapshot.isRed);
    CHECK(snapshot.mulCoef == 1.0, "no extra multiplier");
    if (trial.mode == Mode::Combo) {
        CHECK(snapshot.hitCount >= 5 && snapshot.hitCount <= 10, "real 1172 recomputation");
    } else {
        CHECK_EQ(snapshot.hitCount, 1, "isolated single strike");
    }
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    for (int id : {2178, 2179, 2180}) {
        const auto effect = EffectFactory::getInstance().getEffect(id);
        CHECK(EffectFactory::is_clone_audited(effect), "expected SKILL_EFFECT_AUDITED for " << id);
    }
    for (const auto& row : kCarriers) {
        // Maxima 10000 vs 16000. At 7000 vs 7001 the lower current HP has
        // the higher fraction. At 4000 vs 3999 the attacker is below half.
        run(row, {0, false, 7000, 7000, 75});
        run(row, {1, true,  7000, 7001, 150});
        run(row, {0, false, 4000, 4001, 150});
        run(row, {1, false, 4000, 3999, 75});
        run(row, {0, true,  7000, 7001, 0, Mode::Expired});
        run(row, {1, false, 7000, 7001, 0, Mode::Wrong});
        run(row, {0, true,  7000, 7000, 105, Mode::Stacked});
        run(row, {0, false, 7000, 7001, 0, Mode::EffectsOnly});
        if (row.effect == 2179) run(row, {1, true, 7000, 7001, 150, Mode::Combo});
    }
    run(kCarriers[1], {1, true, 7000, 7001, 0, Mode::Miss});
}
