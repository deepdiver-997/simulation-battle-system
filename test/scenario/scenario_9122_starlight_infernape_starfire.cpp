// R12 / 2237: Starfire on natural prey and actual attack use, healing and consumption.
// DB host 4649, moves and learnsets: https://github.com/SeerAPI/seer-unity-assets
// Starfire blocks HP recovery independently of boosts, but not HP reset.
// Cross the reserve's element with its move's element and measure the post-shield red hit.
#include <algorithm>
#include <array>
#include <iterator>
#include <string>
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
constexpr int kInfernape = 4649;
constexpr int kStarfire = 2237;
constexpr int kProbe = 9122;
constexpr int kWater = 2;
constexpr int kFire = 3;
constexpr int kAttack = 0;
constexpr int kAttribute = 1;
constexpr int kSpecial = 2;
constexpr int kRecover = 3;
constexpr State kInput = State::OPERATION_CHOOSE_SKILL_MEDICAMENT;

ElfPet load_pet(int id, std::array<int, 5> skills, int speed) {
    BattlePetMessage request;
    request.pet_id = id;
    request.chosen_skills_id = skills;
    request.numerical_base = {1000, 1000, 500, 500, speed, 10000};
    if (skills[kRecover] == 20009) {
        // Isolate Photosynthesis's own [43, denominator 2] from its group recovery 201.
        request.disabled_effects.skill_effects = {201};
    }
    auto pet = PetFactory::create_pet(request);
    scenario::set_crit_sixteenths(pet, 0);
    for (auto& move : pet.skills) move.must_hit = 1;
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
    if (!pause) CHECK_EQ(battle.state(), kInput, "round completed without a replacement prompt");
}

void step_to(ScenarioBattle& battle, State state) {
    for (int i = 0; i < 80 && battle.state() != state && !battle.ctx().need_input() &&
                        battle.state() != State::FINISHED; ++i) {
        battle.step();
    }
    CHECK_EQ(battle.state(), state, "reached requested normal-action timing");
}

void check_mark(const BattleContext& ctx, int bearer, bool active, int other_pct = 0,
                bool other_hard_block = false) {
    const auto& rules = ctx.rule_center_;
    const int slot = ctx.on_stage[bearer];
    int count = 0;
    for (const auto& t : rules.entries()) {
        if (t.source_effect_id != kStarfire || rules.is_expired(t, ctx.roundCount)) continue;
        CHECK_EQ(t.category, RuleCategory::HEAL_BLOCK_ALL, "Starfire uses a hard block, not a modifier");
        ++count;
        CHECK_EQ(t.target, bearer, "only the opposing pet receives Starfire");
        CHECK_EQ(t.source_owner, bearer, "the bearer owns the stage lifetime");
        CHECK_EQ(t.source_slot, slot, "ticket follows the actual bearer slot");
        CHECK_EQ(t.scope, EffectScope::ON_STAGE, "the ticket does not survive the bearer leaving");
        CHECK_EQ(t.remaining_rounds, 3, "three rounds including attachment");
    }
    CHECK_EQ(count, active ? 1 : 0, "one active Starfire ticket per bearer, even after refresh");
    CHECK_EQ(ctx.is_heal_blocked_all(bearer, slot), active || other_hard_block,
             "hard block is queried separately for the bearer slot");
    CHECK_EQ(rules.heal_modifier_pct(bearer, slot, ctx.roundCount), other_pct,
             "Starfire never contributes to the additive healing modifier");
}

void add_boost(BattleContext& ctx, int bearer, int pct = 30, int rounds = 3) {
    REQUIRE(ctx.rule_center_.grant_heal_mod_pct(bearer, ctx.on_stage[bearer], kProbe, pct,
                                               rounds, ctx.roundCount) > 0);
}

Events delivered(const Events& events, EventType type, int target) {
    Events result;
    std::copy_if(events.begin(), events.end(), std::back_inserter(result), [=](const BattleEvent& e) {
        return e.type == type && e.target == target;
    });
    return result;
}

void check_heal(ScenarioBattle& battle, const Events& events, int side, int before, int expected) {
    const auto& ws = battle.ctx().ws;
    CHECK_EQ(ws.skill_exec_result[side], SkillExecResult::HIT, "Photosynthesis actually executed");
    CHECK_EQ(battle.pet(side).hp() - before, expected, "actual HP restored");
    CHECK_EQ(ws.last_heal_amount[side], expected, "actual recovery in the healing ledger");
    const auto heals = delivered(events, EventType::EVENT_HEAL_RESTORED, side);
    REQUIRE(heals.size() == (expected ? 1U : 0U));
    if (expected) CHECK_EQ(heals[0].amount, expected, "only positive recovery is delivered");
}

void entry_healing(const ElfPet& ape, const ElfPet& grass, const ElfPet& water) {
    Events events;
    ScenarioBattle battle(party(grass, water), party(ape, water));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    const auto full = battle.dump();
    const auto key = full.find("\"ruleTickets\":[");
    REQUIRE(key != std::string::npos);
    const auto first = full.find('[', key);
    const auto last = full.find(']', first);
    REQUIRE(last != std::string::npos);
    const auto tickets = nlohmann::json::parse(full.substr(first, last - first + 1));
    CHECK(std::any_of(tickets.begin(), tickets.end(), [](const auto& t) {
              return t.at("sourceEffectId") == kStarfire && t.at("target") == 0 &&
                     t.at("category") == static_cast<int>(RuleCategory::HEAL_BLOCK_ALL) &&
                     t.at("sourceSlot") == 0 && t.at("rounds") == 3 && t.at("expired") == false &&
                     !t.contains("healModPct");
          }), "full state exposes the active slot-bound Starfire block on Grass");

    // 10,000 max HP. The +30 source starts one round later and outlasts Starfire.
    constexpr std::array<int, 5> expected{0, 0, 0, 6500, 5000};
    for (int round = 0; round < 5; ++round) {
        CHECK_EQ(ctx.roundCount, round, "observing the intended round");
        if (round == 1) add_boost(ctx, 0);
        if (round == 2) {
            REQUIRE(ctx.grant_immunity(0, ImmunityType::HEAL_BLOCK, coverage_all(), 0, 1) > 0);
        }
        check_mark(ctx, 0, round < 3, round >= 1 && round <= 3 ? 30 : 0);
        battle.pet(0).hp() = 1000;
        events.clear();
        submit(battle, skill(kRecover));
        check_heal(battle, events, 0, 1000, expected[round]);
    }
}

void strong_boost_and_reset(const ElfPet& ape, const ElfPet& grass, const ElfPet& water) {
    Events events;
    ScenarioBattle battle(party(grass, water), party(ape, water));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    add_boost(ctx, 0, 150, 5);
    check_mark(ctx, 0, true, 150);
    battle.pet(0).hp() = 1000;
    events.clear();
    const int last_heal = ctx.ws.last_heal_amount[0];
    const int reset_delta = reset_hp(&ctx, 0, 40);
    CHECK_EQ(reset_delta, 3000, "reset raises HP through Starfire without taking the +150 boost");
    CHECK_EQ(battle.pet(0).hp(), 4000, "reset sets the requested absolute HP percentage");
    CHECK_EQ(ctx.ws.last_heal_amount[0], last_heal, "reset does not alter the healing ledger");
    check_mark(ctx, 0, true, 150);
    submit(battle, skill(kRecover));
    check_heal(battle, events, 0, 4000, 0);

    submit(battle);
    submit(battle);
    CHECK_EQ(ctx.roundCount, 3, "Starfire has expired but the boost remains");
    check_mark(ctx, 0, false, 150);
    REQUIRE(ctx.rule_center_.grant_heal_block_all(0, ctx.on_stage[0], kProbe, 1, ctx.roundCount) > 0);
    check_mark(ctx, 0, false, 150, true);
    battle.pet(0).hp() = 1000;
    events.clear();
    submit(battle, skill(kRecover));
    check_heal(battle, events, 0, 1000, 0);

    check_mark(ctx, 0, false, 150);
    events.clear();
    submit(battle, skill(kRecover));
    check_heal(battle, events, 0, 1000, 9000);  // Boosted healing is now merely capped at max HP.
}

void potion_healing(const ElfPet& ape, const ElfPet& grass, const ElfPet& water) {
    constexpr int kMixedPotion = 300701;  // HP +150, each PP +3
    const Choice potion{Action::USE_MEDICINE, 0};
    ScenarioBattle battle(party(grass, water), party(ape, water), {{kMixedPotion, 2}});
    auto& ctx = battle.ctx();
    battle.start();
    check_mark(ctx, 0, true);
    battle.pet(0).hp() = 1000;
    auto& recover = battle.pet(0).skills[kRecover];
    REQUIRE(recover.maxPP >= 4);
    recover.pp = recover.maxPP - 4;
    submit(battle, potion);
    CHECK_EQ(battle.pet(0).hp(), 1000, "Starfire blocks the normal potion's positive HP gain");
    CHECK_EQ(recover.pp, recover.maxPP - 1, "the potion's PP effect is not healing");
    CHECK_EQ(ctx.seerRobot[0].medicines.at(kMixedPotion), 1, "the blocked HP part does not undo potion use");
    submit(battle);
    submit(battle);
    check_mark(ctx, 0, false);
    REQUIRE(ctx.grant_immunity(0, ImmunityType::HEAL_BLOCK, coverage_all(), 0, 1) > 0);
    submit(battle, potion);
    CHECK_EQ(battle.pet(0).hp(), 1150, "after Starfire expires ordinary heal block still permits the same potion");
}

void bearer_switch(const ElfPet& ape, const ElfPet& grass, const ElfPet& water) {
    ScenarioBattle battle(party(ape, water), party(grass, water));
    const auto& ctx = battle.ctx();
    battle.start();
    check_mark(ctx, 1, true);
    CHECK(!ctx.is_heal_blocked_all(1, 1), "Starfire does not block the reserve on the same side");
    submit(battle, {}, swap_to(1));
    CHECK_EQ(battle.pet(1).id, water.id, "the replacement arrived");
    check_mark(ctx, 1, false);
    CHECK(!ctx.is_heal_blocked_all(1, 0), "the former bearer lost its block on leaving the field");
    submit(battle, {}, swap_to(0));
    CHECK_EQ(battle.pet(1).id, grass.id, "the bearer returned inside the original window");
    check_mark(ctx, 1, false);
}

void check_hit(const BattleEvent& hit, DamageKind kind, int amount, int actor = 0) {
    CHECK_EQ(hit.actor, actor, "damage attributed to the current attacker");
    CHECK_EQ(hit.damage_kind, static_cast<int>(kind), "damage kind and order");
    CHECK_EQ(hit.amount, amount, "actual HP taken by this damage event");
}

void attack_window(const ElfPet& ape, const ElfPet& fire, const ElfPet& water) {
    Events events;
    ScenarioBattle battle(party(ape, water), party(water, fire));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    check_mark(ctx, 1, false);
    submit(battle, skill(kAttribute), swap_to(1));
    CHECK_EQ(battle.pet(1).id, fire.id, "non-prey in slot one");
    CHECK_EQ(ctx.ws.skill_exec_result[0], SkillExecResult::HIT, "real attribute use");
    check_mark(ctx, 1, false);
    submit(battle, skill(kAttack), skill(kAttack), true);
    step_to(battle, State::BATTLE_FIRST_ACTION_START);
    ctx.cannot_act_round[0] = true;
    battle.drive();
    check_mark(ctx, 1, false);

    // Only the final Special can extend the window through its second subsequent round.
    for (int use = 0; use < 3; ++use) {
        events.clear();
        const int hp = battle.pet(1).hp();
        submit(battle, skill(use == 2 ? kSpecial : kAttack), skill(kAttack), true);
        step_to(battle, State::BATTLE_FIRST_SKILL_EFFECT);
        check_mark(ctx, 1, use != 0);
        battle.step();
        CHECK_EQ(battle.state(), State::BATTLE_FIRST_ATTACK_DAMAGE, "skill effect precedes red damage");
        check_mark(ctx, 1, true);
        CHECK_EQ(battle.pet(1).hp(), hp, "the mark was applied before any damage");
        CHECK(delivered(events, EventType::EVENT_TAKE_DAMAGE, 1).empty(), "no pre-red damage event");
        battle.step();
        const auto hits = delivered(events, EventType::EVENT_TAKE_DAMAGE, 1);
        REQUIRE(hits.size() == 2 && hits[0].amount > 1);
        const int red = hits[0].amount;
        check_hit(hits[0], DamageKind::NORMAL, red);
        check_hit(hits[1], DamageKind::PERCENT_VALUE, red / 2);
        CHECK_EQ(hp - battle.pet(1).hp(), red + red / 2,
                 "the first real attack gets its own half-red pink, once even after refresh");
        battle.step();
        check_mark(ctx, 1, true);
        CHECK_EQ(delivered(events, EventType::EVENT_TAKE_DAMAGE, 1).size(), hits.size(),
                 "AFTER_ACTION cannot retroactively add damage");
        battle.drive();
    }
    check_mark(ctx, 1, true);
    submit(battle);
    check_mark(ctx, 1, true);
    submit(battle);
    check_mark(ctx, 1, false);
}

enum class Use { Miss, Sealed, ReplacedByAttribute, ReplacedByAttack };

void attack_use(ElfPet ape, const ElfPet& fire, const ElfPet& water, bool second, Use use) {
    const int actor = second ? 1 : 0;
    const int bearer = 1 - actor;
    ape.numericalProperties[NumericalPropertyIndex::SPEED] = second ? 100 : 500;
    if (use == Use::Miss) {
        ape.skills[kAttack].must_hit = 0;
        ape.skills[kAttack].accuracy = 0;
    }
    const auto caster = party(ape, water);
    const auto foe = party(fire, water);
    Events events;
    ScenarioBattle battle(second ? foe : caster, second ? caster : foe);
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    check_mark(ctx, bearer, false);

    const int seal = use == Use::Sealed ? seal_skill(&ctx, bearer, actor, kProbe, false, true, 1) : 0;
    CHECK(use != Use::Sealed || seal > 0, "install a real attack invalidation");
    const bool attribute = use == Use::ReplacedByAttribute;
    const int selected = use == Use::ReplacedByAttack ? kAttribute : kAttack;
    const int executed = attribute ? kAttribute : kAttack;
    if (selected != executed) ctx.pending_skill_replacement[actor] = {true, actor, executed};
    submit(battle, skill(second ? kAttack : selected), skill(second ? selected : kAttack), true);
    step_to(battle, second ? State::BATTLE_SECOND_SKILL_EFFECT : State::BATTLE_FIRST_SKILL_EFFECT);
    CHECK_EQ(ctx.is_second_mover(actor), second, "real skills resolve in the requested hand");
    check_mark(ctx, bearer, false);
    const auto uses = delivered(events, EventType::EVENT_SKILL_USED, bearer);
    REQUIRE(uses.size() == 1);
    CHECK_EQ(uses[0].actor, actor, "use came from Infernape");
    CHECK_EQ(uses[0].skill_id, ape.skills[executed].id, "use follows the executing move, not the selected move");
    CHECK_EQ(uses[0].used_attribute, attribute, "replacement swaps the real skill type");
    const bool invalid = use == Use::Miss || use == Use::Sealed;
    CHECK_EQ(ctx.ws.skill_exec_result[actor], invalid ? SkillExecResult::SKILL_INVALID : SkillExecResult::HIT,
             "real miss, seal or replacement resolved before SKILL_EFFECT");
    const auto armors = delivered(events, EventType::EVENT_SKILL_ARMOR_RESOLVED, actor);
    REQUIRE(armors.size() == (seal ? 1U : 0U));
    if (seal) CHECK(armors[0].grant_id == seal && armors[0].blocked, "the seal actually blocked the attack");

    const int hp = battle.pet(bearer).hp();
    battle.step();
    CHECK_EQ(battle.state(), second ? State::BATTLE_SECOND_ATTACK_DAMAGE : State::BATTLE_FIRST_ATTACK_DAMAGE,
             "checked immediately after the requested SKILL_EFFECT node");
    check_mark(ctx, bearer, !attribute);
    CHECK_EQ(battle.pet(bearer).hp(), hp, "mark is applied without red damage");
    battle.step();
    const auto hits = delivered(events, EventType::EVENT_TAKE_DAMAGE, bearer);
    if (use == Use::ReplacedByAttack) {
        REQUIRE(hits.size() == 2 && hits[0].amount > 1);
        check_hit(hits[0], DamageKind::NORMAL, hits[0].amount, actor);
        check_hit(hits[1], DamageKind::PERCENT_VALUE, hits[0].amount / 2, actor);
        CHECK_EQ(hp - battle.pet(bearer).hp(), hits[0].amount + hits[0].amount / 2,
                 "a real replacement attack also gets its own first half-red pink");
    } else {
        CHECK(hits.empty(), "miss, sealed attack and replacement attribute do not deal damage");
        CHECK_EQ(battle.pet(bearer).hp(), hp, "bearer HP did not change");
    }
    check_mark(ctx, bearer, !attribute);
}

Events tape_damage(const StateSample& sample) {
    Events result;
    std::copy_if(sample.events.begin(), sample.events.end(), std::back_inserter(result),
                 [](const BattleEvent& e) {
                     return e.target == 1 && (e.type == EventType::EVENT_TAKE_DAMAGE ||
                                              e.type == EventType::EVENT_DAMAGE_PACKET);
                 });
    return result;
}

void check_powder_lethal(ScenarioBattle& battle, EventStageIdentity bearer, int hp, int red, int pink_count) {
    auto& ctx = battle.ctx();
    const auto& sample = ctx.tape_.samples().back();
    CHECK_EQ(sample.state, static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE), "the full chain is on the red step");
    CHECK_EQ(sample.pet_slot[1], bearer.slot, "the tape still shows the original bearer slot");
    CHECK_EQ(sample.pet_epoch[1], bearer.epoch, "the tape still shows the original bearer epoch");
    const auto hits = tape_damage(sample);
    REQUIRE(hits.size() == static_cast<std::size_t>(pink_count + 2));
    CHECK_EQ(hits.front().type, EventType::EVENT_TAKE_DAMAGE, "first entry is actual red");
    check_hit(hits.front(), DamageKind::NORMAL, red);
    hp -= hits.front().amount;
    for (int i = 1; i <= pink_count; ++i) {
        CHECK(hp > 0, "the bearer survived red and any earlier pink");
        CHECK_EQ(hits[i].type, EventType::EVENT_TAKE_DAMAGE, "pink is actual damage");
        check_hit(hits[i], DamageKind::PERCENT_VALUE, red / 2);
        hp -= hits[i].amount;
    }
    CHECK_EQ(hp, 0, "only the final pink reduces HP to zero");
    CHECK_EQ(sample.hp[1], 0, "the tape records zero HP after the chain");
    CHECK_EQ(battle.pet(1).hp(), 0, "the bearer is actually down");
    const auto& packet = hits.back();
    CHECK_EQ(packet.type, EventType::EVENT_DAMAGE_PACKET, "true follow-up is tape-only");
    check_hit(packet, DamageKind::TRUE_DMG, 0);
    CHECK_EQ(packet.nominal_amount, red, "unapplied true damage still shows the nominal red amount");
    CHECK_EQ(packet.target_stage.slot, bearer.slot, "packet is tied to the downed slot");
    CHECK_EQ(packet.target_stage.epoch, bearer.epoch, "packet is tied to the downed stage epoch");
    CHECK_EQ(packet.state, sample.state, "packet belongs to the same attack");
    const auto& last = ctx.last_landed_hit[1][bearer.slot];
    CHECK_EQ(last.actor, 0, "packet does not overwrite the attacker's damage attribution");
    CHECK_EQ(last.kind, static_cast<int>(DamageKind::PERCENT_VALUE), "last actual damage stays pink");
    CHECK_EQ(last.amount, red / 2, "last actual damage is not the nominal true damage");

    battle.drive();
    CHECK_EQ(battle.state(), State::CHOOSE_AFTER_DEATH, "real death goes to the replacement prompt");
    battle.submit_operation(1, Action::CHOOSE_PET, 1);
    CHECK_EQ(battle.state(), kInput, "the replacement finishes the round");
    CHECK_EQ(ctx.on_stage[1], 1, "reserve took the stage");
    CHECK(ctx.watcher_valid_id[1] != bearer.epoch, "replacement has a different stage epoch");
    int exhaustions = 0;
    int deaths = 0;
    for (const auto& entry : ctx.tape_.samples()) {
        for (const auto& event : entry.events) {
            if (event.type == EventType::EVENT_HP_EXHAUSTED) {
                ++exhaustions;
                CHECK_EQ(event.actor, 0, "the pink hit owns exhaustion");
                CHECK_EQ(event.target, 1, "the original bearer was exhausted");
                CHECK_EQ(event.damage_kind, static_cast<int>(DamageKind::PERCENT_VALUE),
                         "the zero-HP true packet must not signal exhaustion");
            }
            if (event.type == EventType::EVENT_DEATH) {
                ++deaths;
                CHECK_EQ(event.actor, 0, "the attacker owns the one formal death");
                CHECK_EQ(event.target, 1, "death belongs to the bearer side");
                CHECK_EQ(event.slot, bearer.slot, "death belongs to the original bearer slot");
            }
        }
    }
    CHECK_EQ(exhaustions, 1, "exactly one HP_EXHAUSTED signal through death and replacement");
    CHECK_EQ(deaths, 1, "exactly one formal death through replacement");
}

int reserve_hit(const ElfPet& ape, const ElfPet& grass, const ElfPet& reserve,
                bool water, int lethal_hp = 0, bool fully_shielded = false) {
    Events events;
    ScenarioBattle battle(party(ape, reserve), party(grass, reserve));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    check_mark(ctx, 1, true);
    add_boost(ctx, 1);
    submit(battle, swap_to(1));
    CHECK_EQ(battle.pet(0).id, reserve.id, "caster left and the reserve is now attacking");
    CHECK_EQ(reserve.elementalAttributes[0] == kWater || reserve.elementalAttributes[1] == kWater,
             water, "reserve type controls consumption");
    CHECK_EQ(reserve.skills[kAttack].element[0] == kWater, !water, "move has the opposite type test");
    check_mark(ctx, 1, true, 30);
    events.clear();
    submit(battle, skill(kAttack), skill(kRecover), true);
    step_to(battle, State::BATTLE_FIRST_ATTACK_DAMAGE);
    const int shield = fully_shielded ? 10000 : 9;
    battle.pet(1).shield_bank_.add(0, shield, kProbe, 0);
    battle.pet(1).hp() = lethal_hp ? lethal_hp : 3000;
    const int hp = battle.pet(1).hp();
    const EventStageIdentity bearer{ctx.on_stage[1], ctx.watcher_valid_id[1]};
    if (lethal_hp) ctx.enable_tape(true);
    ctx.seed_rng(kProbe);
    battle.step();
    if (lethal_hp) {
        REQUIRE(water);
        const int red = ctx.ws.raw_attack_damage[0] - shield;
        REQUIRE(red > 1);
        check_mark(ctx, 1, false, 30);
        check_powder_lethal(battle, bearer, hp, red, 1);
        return red;
    }
    const auto hits = delivered(events, EventType::EVENT_TAKE_DAMAGE, 1);
    if (fully_shielded) {
        const int raw = ctx.ws.raw_attack_damage[0];
        REQUIRE(water && raw > 0 && raw < shield);
        CHECK_EQ(battle.pet(1).shield_bank_.total(), shield - raw, "the shield absorbs the entire Water hit");
        CHECK_EQ(battle.pet(1).hp(), hp, "no red, pink or true damage reaches HP");
        CHECK(hits.empty(), "a fully absorbed Water attack delivers no damage event");
        check_mark(ctx, 1, true, 30);
        battle.drive();
        check_heal(battle, events, 1, hp, 0);
        check_mark(ctx, 1, true, 30);
        return 0;
    }
    REQUIRE(hits.size() == (water ? 3U : 2U));
    const int red = hits[0].amount;
    REQUIRE(red > 1);
    CHECK_EQ(red, ctx.ws.raw_attack_damage[0] - shield, "actual red after partial absorption");
    check_hit(hits[0], DamageKind::NORMAL, red);
    check_hit(hits[1], DamageKind::PERCENT_VALUE, red / 2);
    if (water) check_hit(hits[2], DamageKind::TRUE_DMG, red);
    CHECK_EQ(hp - battle.pet(1).hp(), red + red / 2 + (water ? red : 0), "exact damage chain");
    check_mark(ctx, 1, !water, 30);
    const int before = battle.pet(1).hp();
    battle.drive();
    check_heal(battle, events, 1, before, water ? 6500 : 0);
    check_mark(ctx, 1, !water, 30);
    if (water) {
        // Still inside the original three rounds. A leftover listener would fire again.
        events.clear();
        submit(battle, skill(kAttack));
        const auto next = delivered(events, EventType::EVENT_TAKE_DAMAGE, 1);
        REQUIRE(next.size() == 1 && next[0].amount > 0);
        check_hit(next[0], DamageKind::NORMAL, next[0].amount);
    }
    return red;
}

int independent_marks(const ElfPet& lisa, const ElfPet& ape, const ElfPet& water, int lethal_hp = 0) {
    ScenarioBattle battle(party(lisa, ape), party(water, lisa));
    auto& ctx = battle.ctx();
    ctx.enable_tape(true);
    battle.start();
    const auto flora_active = [&] {
        const auto& watchers = ctx.event_center_.watchers();
        return std::any_of(watchers.begin(), watchers.end(), [&](const auto& entry) {
            const auto& w = entry.second;
            return w.type == EventType::EVENT_TAKE_DAMAGE && w.source_effect_id == 2235 && w.owner == 1
                && w.valid_id_ == ctx.watcher_valid_id[1] && ctx.roundCount < w.register_round + w.duration_rounds;
        });
    };
    const auto handle = [&] {
        for (const auto& t : ctx.rule_center_.entries()) {
            if (t.category == RuleCategory::HEAL_BLOCK_ALL && t.source_effect_id == kStarfire
                && t.target == 1 && !ctx.rule_center_.is_expired(t, ctx.roundCount)) return t.source_id;
        }
        return 0;
    };
    REQUIRE(flora_active());
    submit(battle, swap_to(1));
    CHECK_EQ(battle.pet(0).id, kInfernape, "Infernape took over from Lisa");
    REQUIRE(flora_active());
    add_boost(ctx, 1, 150);
    check_mark(ctx, 1, false, 150);
    submit(battle, skill(kAttack), {}, true);
    step_to(battle, State::BATTLE_FIRST_SKILL_EFFECT);
    check_mark(ctx, 1, false, 150);
    battle.step();
    CHECK_EQ(battle.state(), State::BATTLE_FIRST_ATTACK_DAMAGE, "first real Fire attack is ready for red");
    CHECK_EQ(ctx.ws.skill_exec_result[0], SkillExecResult::HIT, "no fake seal or invalid attack");
    REQUIRE(flora_active());
    check_mark(ctx, 1, true, 150);
    const int fire = handle();
    REQUIRE(fire > 0);
    const EventStageIdentity bearer{ctx.on_stage[1], ctx.watcher_valid_id[1]};
    if (!lethal_hp) {
        // A queued hit from the former occupant (or from this slot's previous stage)
        // must not interact with the two live mark watchers on the current occupant.
        Events stale_events;
        ctx.event_center_.set_delivery_sink(&stale_events);
        const int before = battle.pet(1).hp();
        BattleEvent stale{EventType::EVENT_TAKE_DAMAGE, 0, 1, 30,
                          static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE)};
        stale.damage_kind = static_cast<int>(DamageKind::NORMAL);
        stale.actor_stage = {ctx.on_stage[0], ctx.watcher_valid_id[0]};
        stale.target_stage = {1, bearer.epoch};
        ctx.event_center_.emit(stale);
        stale.target_stage = {bearer.slot, bearer.epoch - 1};
        ctx.event_center_.emit(stale);
        ctx.event_center_.drain(&ctx, ctx.roundCount, ctx.watcher_valid_id);
        ctx.event_center_.set_delivery_sink(ctx.tape_.event_sink());
        CHECK_EQ(stale_events.size(), 2U, "stale hits produce no follow-up damage packets");
        CHECK_EQ(battle.pet(1).hp(), before, "stale hits cannot damage the current stage");
        CHECK(flora_active() && handle() == fire, "stale hits cannot consume or refresh current marks");
    }
    if (lethal_hp) battle.pet(1).hp() = lethal_hp;
    const int hp = battle.pet(1).hp();
    ctx.seed_rng(kProbe);
    battle.step();
    CHECK(!flora_active(), "a Fire attacker consumes Starflora only, even after lethal pink");
    CHECK_EQ(handle(), fire, "the live Starfire handle was neither consumed nor re-granted");
    check_mark(ctx, 1, true, 150);

    const auto& sample = ctx.tape_.samples().back();
    CHECK_EQ(sample.state, static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE), "read the actual damage step");
    const int red = ctx.resolvedDamage.final;
    REQUIRE(red > 1);
    if (lethal_hp) {
        check_powder_lethal(battle, bearer, hp, red, 2);
        return red;
    }
    const auto hits = tape_damage(sample);
    REQUIRE(hits.size() == 4);
    for (const auto& hit : hits) {
        CHECK_EQ(hit.type, EventType::EVENT_TAKE_DAMAGE, "nonlethal follow-ups take real HP");
    }
    check_hit(hits[0], DamageKind::NORMAL, red);
    check_hit(hits[1], DamageKind::PERCENT_VALUE, red / 2);
    check_hit(hits[2], DamageKind::PERCENT_VALUE, red / 2);
    check_hit(hits[3], DamageKind::TRUE_DMG, red);
    const int after = hp - 2 * red - 2 * (red / 2);
    REQUIRE(after > 0);
    CHECK_EQ(sample.hp[1], after, "exact tape damage chain on the first real attack");
    heal_amount(&ctx, 1, 100);
    CHECK_EQ(battle.pet(1).hp(), after, "unconsumed Starfire still blocks recovery even with +150%");
    return red;
}

void native_recovery(const ElfPet& ape, const ElfPet& grass, const ElfPet& light, const ElfPet& water) {
    Events events;
    ScenarioBattle battle(party(ape, light), party(grass, water));
    for (const int element : light.elementalAttributes) {
        CHECK(element != kFire && element != kWater, "control neither reapplies nor consumes Starfire");
    }
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    for (const bool blocked : {true, false}) {
        check_mark(ctx, 1, blocked);
        submit(battle, skill(kAttack), {}, true);
        step_to(battle, State::BATTLE_FIRST_ATTACK_DAMAGE);
        auto& trait = ctx.trait_state_[1].own;
        trait.kind = TraitKind::Revival;
        trait.args[0] = 8;
        trait.proc_forced = true;
        const int max_hp = battle.pet(1).numericalBase[NumericalPropertyIndex::HP];
        const int start_hp = max_hp / 8;
        battle.pet(1).hp() = start_hp;
        events.clear();
        battle.step();
        const auto hits = delivered(events, EventType::EVENT_TAKE_DAMAGE, 1);
        REQUIRE(hits.size() == (blocked ? 2U : 1U) && hits[0].amount > 1);
        const int red = hits[0].amount;
        REQUIRE(red + red / 2 < start_hp);
        CHECK_EQ(battle.pet(1).hp(), blocked ? start_hp - red - red / 2 : max_hp,
                 "native Revival trait refills only when Starfire is absent");
        battle.drive();
        if (blocked) {
            submit(battle, swap_to(1));
            CHECK_EQ(battle.pet(0).id, light.id, "non-Fire teammate replaces Infernape before the control attack");
            submit(battle);
        }
    }
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto ape = load_pet(kInfernape, {10086, 20001, 10412, 20043, 37382}, 500);
    const auto grass = load_pet(3, {10003, 20001, 10001, 20009, 20008}, 300);
    const auto fire = load_pet(9, {10006, 20014, 10007, 10028, 10035}, 300);
    const auto water = load_pet(6, {10004, 20010, 10018, 10024, 10046}, 400);
    const auto light = load_pet(239, {10186, 10004, 10047, 10297, 10628}, 400);
    const auto lisa = load_pet(4647, {10001, 20001, 10003, 28733, 37380}, 500);
    CHECK_EQ(ape.soulMark.id, kStarfire, "factory selected real 2237");
    CHECK_EQ(ape.soulMark.monster_id, kInfernape, "factory matched the exact DB host");
    entry_healing(ape, grass, water);
    strong_boost_and_reset(ape, grass, water);
    potion_healing(ape, grass, water);
    native_recovery(ape, grass, light, water);
    bearer_switch(ape, grass, water);
    attack_window(ape, fire, water);
    for (const bool second : {false, true}) {
        for (const Use use : {Use::Miss, Use::Sealed, Use::ReplacedByAttribute, Use::ReplacedByAttack}) {
            attack_use(ape, fire, water, second, use);
        }
    }
    (void)reserve_hit(ape, grass, light, false);
    (void)reserve_hit(ape, grass, water, true, 0, /*fully_shielded=*/true);
    const int red = reserve_hit(ape, grass, water, true);
    (void)reserve_hit(ape, grass, water, true, red + red / 2);
    const int layered_red = independent_marks(lisa, ape, water);
    (void)independent_marks(lisa, ape, water, layered_red + 2 * (layered_red / 2));
}
