// R12 / 2235: Starflora on entry and attack use, outgoing mitigation and incoming follow-ups.
// DB host 4647 and elemental fixtures: https://github.com/SeerAPI/seer-unity-assets
// Replay the same ordinary hit before, during and after the window. A Fire reserve
// using a non-Fire attack isolates the current opponent's element from the move.
#include <algorithm>
#include <array>
#include <iterator>
#include <vector>

#include <entities/pet_factory.h>
#include <nlohmann/json.hpp>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;
using Party = std::array<ElfPet, 6>;
using Events = std::vector<BattleEvent>;
constexpr int kLisa = 4647;
constexpr int kStarflora = 2235;
constexpr int kProbe = 9121;
constexpr int kAttack = 0;
constexpr int kAttribute = 1;
constexpr State kInput = State::OPERATION_CHOOSE_SKILL_MEDICAMENT;

ElfPet load_pet(int id, std::array<int, 5> skills, int speed) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = skills;
    request.numerical_base = {1000, 1000, 500, 500, speed, 10000};
    auto pet = PetFactory::create_pet(request);
    scenario::set_crit_sixteenths(pet, 0);
    pet.skills[kAttack].must_hit = 1;
    return pet;
}

Party party(const ElfPet& front, const ElfPet& bench) {
    const auto empty = PetFactory::create_empty_pet();
    return {front, bench, empty, empty, empty, empty};
}

struct Choice {
    Action action = Action::NONE;
    int slot = -1;
};

Choice skill(int slot) { return {Action::SELECT_SKILL, slot}; }
Choice swap_to(int slot) { return {Action::CHOOSE_PET, slot}; }

void submit(ScenarioBattle& battle, Choice left = {}, Choice right = {}, bool pause = false) {
    CHECK_EQ(battle.state(), kInput, "input comes from the real FSM");
    battle.submit_operation(0, left.action, left.slot);
    battle.ctx().debug_step_mode = pause;
    battle.submit_operation(1, right.action, right.slot);
    battle.ctx().debug_step_mode = false;
    if (!pause) {
        CHECK_EQ(battle.state(), kInput, "round completed without a replacement prompt");
    }
}

void step_to(ScenarioBattle& battle, State state) {
    for (int i = 0; i < 80 && battle.state() != state && !battle.ctx().need_input() &&
                        battle.state() != State::FINISHED; ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), state, "reached requested normal-action timing");
}

bool marked(const BattleContext& ctx, int side) {
    for (const auto& [id, w] : ctx.event_center_.watchers()) {
        if (w.owner == side && w.source_effect_id == kStarflora &&
            w.type == EventType::EVENT_TAKE_DAMAGE &&
            (!w.duration_rounds || ctx.roundCount < w.register_round + w.duration_rounds) &&
            (w.scope_ == WatcherScope::TEAM || w.valid_id_ == ctx.watcher_valid_id[side])) {
            return true;
        }
    }
    return false;
}

Events damage_to(const Events& events, int side) {
    Events hits;
    std::copy_if(events.begin(), events.end(), std::back_inserter(hits), [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.target == side;
    });
    return hits;
}

void check_hit(const BattleEvent& hit, int actor, DamageKind kind, int amount) {
    CHECK_EQ(hit.actor, actor, "damage attributed to the current attacker");
    CHECK_EQ(hit.damage_kind, static_cast<int>(kind), "damage kind and order");
    CHECK_EQ(hit.amount, amount, "actual HP taken by this damage event");
}

// In these duels side 1 is slower. Reset variance at the damage roll itself so the
// first mover's choice and the number of earlier rolls cannot affect the comparison.
int reply(ScenarioBattle& battle, Events& events, bool half, int shield = 0) {
    auto& ctx = battle.ctx();
    step_to(battle, State::BATTLE_SECOND_ATTACK_DAMAGE);
    events.clear();
    const int hp = battle.pet(0).hp();
    if (shield) {
        battle.pet(0).shield_bank_.add(0, shield, kProbe, 0);
    }
    ctx.seed_rng(kProbe);
    battle.step();
    const int raw = ctx.ws.raw_attack_damage[1];
    const int expected = (half ? raw / 2 : raw) - shield;
    const auto hits = damage_to(events, 0);
    REQUIRE(expected > 0 && hits.size() == 1);
    check_hit(hits[0], 1, DamageKind::NORMAL, expected);
    CHECK_EQ(hp - battle.pet(0).hp(), expected, "only the holder's outgoing red is reduced before shield");
    battle.drive();
    return raw;
}

void entry_and_switches(const ElfPet& lisa, const ElfPet& water, const ElfPet& grass) {
    {
        Events events;
        ScenarioBattle battle(party(lisa, grass), party(water, grass));
        auto& ctx = battle.ctx();
        ctx.event_center_.set_delivery_sink(&events);
        battle.start();
        const auto snap = nlohmann::json::parse(ctx.getStateJson());
        const auto& watchers = snap.at("player1").at("effects").at("watchers");
        CHECK(std::any_of(watchers.begin(), watchers.end(), [](const auto& w) {
                  return w.at("sourceEffectId") == kStarflora && w.at("remaining") == 3 &&
                         w.at("event") == static_cast<int>(EventType::EVENT_TAKE_DAMAGE);
              }), "Water displays the active three-round Starflora watcher on entry");
        int baseline = 0;
        for (int round = 0; round < 4; ++round) {
            CHECK_EQ(ctx.roundCount, round, "observing the intended round");
            CHECK_EQ(marked(ctx, 1), round < 3, "entry covers rounds one through three");
            CHECK(!marked(ctx, 0), "Lisa does not mark herself");
            submit(battle, {}, skill(kAttack), true);
            const int raw = reply(battle, events, round < 3);
            if (round == 0) {
                baseline = raw;
            }
            CHECK_EQ(raw, baseline, "same Water attack and roll through natural expiry");
        }
    }
    {
        Events events;
        ScenarioBattle battle(party(lisa, grass), party(water, grass));
        battle.ctx().event_center_.set_delivery_sink(&events);
        battle.start();
        REQUIRE(marked(battle.ctx(), 1));
        submit(battle, {}, swap_to(1));
        CHECK_EQ(battle.pet(1).id, grass.id, "holder left the stage");
        CHECK(!marked(battle.ctx(), 1), "replacement does not inherit Starflora");
        submit(battle, {}, swap_to(0));
        CHECK_EQ(battle.pet(1).id, water.id, "original holder returned inside the old window");
        CHECK(!marked(battle.ctx(), 1), "the old mark did not resume on return");
        submit(battle, {}, skill(kAttack), true);
        const int full = reply(battle, events, false);
        submit(battle, swap_to(1));
        submit(battle, swap_to(0));
        CHECK_EQ(battle.pet(0).id, kLisa, "Lisa reentered against Water");
        REQUIRE(marked(battle.ctx(), 1));
        submit(battle, {}, skill(kAttack), true);
        const int raw = reply(battle, events, true);
        CHECK_EQ(raw, full, "reentry reapplies the reduction to the same Water attack");
    }
}

void attack_window(const ElfPet& lisa, const ElfPet& grass, const ElfPet& water) {
    Events events;
    int before = 0, after = 0;
    ScenarioBattle battle(party(lisa, water), party(grass, water));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    CHECK(!marked(ctx, 1), "Grass is not natural prey on entry");
    submit(battle, {}, skill(kAttack), true);
    const int full = reply(battle, events, false);

    // Read-only probes bracket REDUCE_PCT on the holder's counterattack.
    ctx.register_damage_effect(DamagePhase::REDUCE_FLAT, 0, DamageEffectCategory::DETECT,
        [&](BattleContext* c, int) {
            if (c->resolvedDamage.attackerId == 1) before = c->resolvedDamage.final;
        });
    ctx.register_damage_effect(DamagePhase::FLOOR, 1, DamageEffectCategory::DETECT,
        [&](BattleContext* c, int) {
            if (c->resolvedDamage.attackerId == 1) after = c->resolvedDamage.final;
        });
    constexpr int kShield = 9;
    int caster_red = 0;
    for (int use = 0; use < 3; ++use) {
        events.clear();
        submit(battle, skill(kAttack), skill(kAttack), true);
        step_to(battle, State::BATTLE_FIRST_ATTACK_DAMAGE);
        const int hp = battle.pet(1).hp();
        if (use) battle.pet(1).shield_bank_.add(0, kShield, kProbe, 0);
        ctx.seed_rng(kProbe);
        battle.step();
        const auto hits = damage_to(events, 1);
        REQUIRE(hits.size() == (use ? 2U : 1U));
        if (!use) caster_red = ctx.ws.raw_attack_damage[0];
        const int red = caster_red - (use ? kShield : 0);
        REQUIRE(red > 1);
        check_hit(hits[0], 0, DamageKind::NORMAL, red);
        if (use) check_hit(hits[1], 0, DamageKind::PERCENT_VALUE, red / 2);
        CHECK_EQ(hp - battle.pet(1).hp(), red + (use ? red / 2 : 0),
                 "caster deals full red and only an existing mark adds post-shield pink");
        step_to(battle, State::BATTLE_FIRST_AFTER_ACTION);
        CHECK_EQ(marked(ctx, 1), use != 0, "no retroactive mark on the attaching blow");
        battle.step();
        CHECK(marked(ctx, 1), "actual attack use applies or refreshes at AFTER_ACTION");
        CHECK_EQ(damage_to(events, 1).size(), hits.size(), "application never replays the triggering hit");
        before = after = 0;
        const int raw = reply(battle, events, true, kShield);
        CHECK_EQ(raw, full, "same attack as the no-mark control");
        CHECK_EQ(before, full, "unchanged through flat reduction");
        CHECK_EQ(after, full / 2, "halved exactly once by the start of FLOOR, even after refresh");
    }
    events.clear();
    battle.pet(1).shield_bank_.add(0, 10000, kProbe, 0);
    const int hp = battle.pet(1).hp();
    submit(battle, skill(kAttack));
    CHECK(battle.pet(1).shield_bank_.quantity_of(kProbe) < 10000, "the shield absorbed a real hit");
    CHECK(damage_to(events, 1).empty(), "zero actual red produces no pink");
    CHECK_EQ(battle.pet(1).hp(), hp, "full absorption protects all HP");
}

void unsuccessful_use(ElfPet lisa, const ElfPet& grass, const ElfPet& water, bool miss) {
    lisa.numericalProperties[NumericalPropertyIndex::SPEED] = 100;
    if (miss) {
        lisa.skills[kAttack].must_hit = 0;
        lisa.skills[kAttack].accuracy = 0;
    }
    Events events;
    ScenarioBattle battle(party(grass, water), party(lisa, water));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    submit(battle, skill(kAttribute), skill(kAttribute));
    CHECK_EQ(ctx.ws.skill_exec_result[1], SkillExecResult::HIT, "Lisa used a real attribute skill");
    CHECK(!marked(ctx, 0), "attribute use does not mark");
    submit(battle, skill(kAttribute), skill(kAttack), true);
    step_to(battle, State::BATTLE_SECOND_ACTION_START);
    ctx.cannot_act_round[1] = true;
    battle.drive();
    CHECK(!marked(ctx, 0), "a skipped attack selection does not mark");
    for (int use = 0; use < 2; ++use) {
        events.clear();
        if (!miss) REQUIRE(seal_skill(&ctx, 0, 1, kProbe, false, true, 1) > 0);
        submit(battle, skill(kAttribute), skill(kAttack), true);
        step_to(battle, State::BATTLE_SECOND_AFTER_ACTION);
        CHECK_EQ(ctx.ws.skill_exec_result[1], SkillExecResult::SKILL_INVALID, "missed or sealed attack");
        CHECK(damage_to(events, 0).empty(), "no red was needed for application");
        CHECK_EQ(marked(ctx, 0), use != 0, "second mover also waits for AFTER_ACTION");
        battle.step();
        CHECK(marked(ctx, 0), "unsuccessful use still applies or refreshes Starflora");
        battle.drive();
    }
    submit(battle);
    CHECK(marked(ctx, 0), "refresh extends beyond the original three rounds");
    submit(battle);
    CHECK(!marked(ctx, 0), "refresh round counts as the first of three");
}

Events tape_events(const BattleContext& ctx, EventType type) {
    Events events;
    for (const auto& sample : ctx.tape_.samples()) {
        std::copy_if(sample.events.begin(), sample.events.end(), std::back_inserter(events),
                     [=](const BattleEvent& e) { return e.type == type; });
    }
    return events;
}

int fire_consumes(const ElfPet& lisa, const ElfPet& grass, const ElfPet& fire, int lethal_hp = 0) {
    Events events;
    int pink_calls = 0;
    std::size_t observed = 0;
    ScenarioBattle battle(party(lisa, fire), party(grass, fire));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    submit(battle, skill(kAttack));
    REQUIRE(marked(ctx, 1));
    submit(battle, swap_to(1), skill(kAttack), true);
    const int raw = reply(battle, events, true);
    CHECK_EQ(battle.pet(0).id, fire.id, "the current opponent is the Fire reserve");
    REQUIRE(marked(ctx, 1));
    CHECK(fire.skills[kAttack].element[0] != fire.elementalAttributes[0],
          "a non-Fire move tests the pet element");

    ctx.event_center_.register_watcher(EventType::EVENT_TAKE_DAMAGE, 1, ctx.roundCount, 2, false,
        [&](BattleContext* c, const BattleEvent& e) {
            if (e.target != 1) return;
            ++observed;
            if (e.damage_kind == static_cast<int>(DamageKind::TRUE_DMG)) {
                CHECK(!marked(*c, 1), "true follow-up is delivered after Starflora is consumed");
            }
        }, WatcherScope::ON_STAGE, ctx.watcher_valid_id[1], kProbe);
    ctx.register_pink_damage_effect(PinkDamagePhase::RESIST, 1, [](BattleContext* c, int) {
        CHECK(marked(*c, 1), "Starflora is still active when pink resolution begins");
    });
    ctx.register_pink_damage_effect(PinkDamagePhase::FINAL, 1, [&](BattleContext* c, int) {
        ++pink_calls;
        CHECK(marked(*c, 1), "Starflora is still active at the end of pink resolution");
    });
    submit(battle, skill(kAttack), skill(kAttack), true);
    step_to(battle, State::BATTLE_FIRST_ATTACK_DAMAGE);
    constexpr int kShield = 9;
    battle.pet(1).shield_bank_.add(0, kShield, kProbe, 0);
    if (lethal_hp) battle.pet(1).hp() = lethal_hp;
    const int hp = battle.pet(1).hp();
    const EventStageIdentity bearer{ctx.on_stage[1], ctx.watcher_valid_id[1]};
    ctx.enable_tape(true);
    ctx.seed_rng(kProbe);
    battle.step();
    const auto hits = damage_to(tape_events(ctx, EventType::EVENT_TAKE_DAMAGE), 1);
    const int red = ctx.ws.raw_attack_damage[0] - kShield;
    REQUIRE(red > 1 && hits.size() == (lethal_hp ? 2U : 3U));
    check_hit(hits[0], 0, DamageKind::NORMAL, red);
    check_hit(hits[1], 0, DamageKind::PERCENT_VALUE, red / 2);
    CHECK_EQ(pink_calls, 1, "one pink settlement per actual red hit");
    CHECK_EQ(observed, hits.size(), "consuming Starflora preserves an unrelated damage watcher");
    CHECK(!marked(ctx, 1), "consumed before natural expiry");
    if (lethal_hp) {
        CHECK_EQ(battle.pet(1).hp(), 0, "pink alone defeats the bearer");
        battle.drive();  // Include formal death settlement, not just the attack state.
        const auto packets = tape_events(ctx, EventType::EVENT_DAMAGE_PACKET);
        REQUIRE(packets.size() == 1);
        check_hit(packets.front(), 0, DamageKind::TRUE_DMG, 0);
        CHECK_EQ(packets.front().nominal_amount, red, "tape retains the full attempted true damage");
        CHECK_EQ(packets.front().target, 1, "packet is addressed to the bearer");
        CHECK(packets.front().target_stage == bearer, "packet retains the defeated bearer's slot and epoch");
        CHECK_EQ(tape_events(ctx, EventType::EVENT_TAKE_DAMAGE).size(), 2U, "packet is not an actual damage event");
        const auto exhaustions = tape_events(ctx, EventType::EVENT_HP_EXHAUSTED);
        REQUIRE(exhaustions.size() == 1);
        CHECK_EQ(exhaustions.front().damage_kind, static_cast<int>(DamageKind::PERCENT_VALUE),
                 "only the pink hit exhausts HP");
        const auto deaths = tape_events(ctx, EventType::EVENT_DEATH);
        REQUIRE(deaths.size() == 1);
        CHECK(deaths.front().actor == 0 && deaths.front().target == 1 && deaths.front().slot == bearer.slot,
              "one formal death for the defeated bearer, credited to the attacker");
    } else {
        check_hit(hits[2], 0, DamageKind::TRUE_DMG, red);
        CHECK_EQ(hp - battle.pet(1).hp(), red + red / 2 + red, "no recursive follow-ups");
        ctx.enable_tape(false);
        ctx.event_center_.set_delivery_sink(&events);
        const int restored = reply(battle, events, false);
        CHECK_EQ(restored, raw, "the same hit against Fire returns to full damage immediately");
    }
    return red;
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto lisa = load_pet(kLisa, {10001, 20001, 10003, 28733, 37380}, 500);
    const auto grass = load_pet(3, {10001, 20001, 10003, 10002, 20008}, 300);
    const auto water = load_pet(6, {10004, 20010, 10018, 10024, 10046}, 400);
    const auto fire = load_pet(9, {10006, 20014, 10007, 10028, 10035}, 600);
    CHECK_EQ(lisa.soulMark.id, kStarflora, "factory selected real 2235");
    CHECK_EQ(lisa.soulMark.monster_id, kLisa, "factory matched the exact DB host");
    entry_and_switches(lisa, water, grass);
    attack_window(lisa, grass, water);
    unsuccessful_use(lisa, grass, water, true);
    unsuccessful_use(lisa, grass, water, false);
    const int red = fire_consumes(lisa, grass, fire);
    (void)fire_consumes(lisa, grass, fire, red + red / 2);
}
