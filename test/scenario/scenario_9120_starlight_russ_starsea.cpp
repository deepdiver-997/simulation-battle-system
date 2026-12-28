// R12 / 2236: Starsea entry, normal attack use, seal, and actual red-damage settlement.
// DB effect_icon 1848 / effect_des 269: https://github.com/SeerAPI/seer-unity-assets
// The swapped Grass opponent locks the text interpretation: half pink, then full true.
// Use real 4648, its DB moves, and elemental matchups. Observe rule tickets, actual
// skill resolution, and delivered damage; never read Starsea's internal storage.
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
constexpr int kRuss = 4648;
constexpr int kStarsea = 2236;
constexpr int kProbe = 9120;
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
    pet.skills[kAttack].must_hit = 1;  // Explicit deterministic hit except in the miss fixture.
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

bool has_ban(const BattleContext& ctx, int side, int effect) {
    const auto& rules = ctx.rule_center_;
    return std::any_of(rules.entries().begin(), rules.entries().end(), [&](const RuleTicket& t) {
        return t.category == RuleCategory::SKILL_BAN && t.source_effect_id == effect &&
               t.target == side && !rules.is_expired(t, ctx.roundCount);
    });
}

bool starsea(const BattleContext& ctx, int side) { return has_ban(ctx, side, kStarsea); }

std::vector<BattleEvent> damage_to(const std::vector<BattleEvent>& events, int side) {
    std::vector<BattleEvent> hits;
    std::copy_if(events.begin(), events.end(), std::back_inserter(hits), [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.target == side;
    });
    return hits;
}

void check_hit(const BattleEvent& hit, int actor, DamageKind kind, int amount) {
    CHECK_EQ(hit.actor, actor, "attributed to the side dealing the triggering blow");
    CHECK_EQ(hit.damage_kind, static_cast<int>(kind), "damage pipeline kind and order");
    CHECK_EQ(hit.amount, amount, "actual HP taken by this damage event");
}

void check_display(ScenarioBattle& battle, int side) {
    // Only parse this valid array; unrelated full-state sections have legacy JSON issues.
    const auto full = battle.dump();
    const auto key = full.find("\"ruleTickets\":[");
    REQUIRE(key != std::string::npos);
    const auto first = full.find('[', key);
    const auto last = full.find(']', first);
    REQUIRE(last != std::string::npos);
    const auto tickets = nlohmann::json::parse(full.substr(first, last - first + 1));
    CHECK(std::any_of(tickets.begin(), tickets.end(), [=](const auto& t) {
              return t.at("sourceEffectId") == kStarsea && t.at("target") == side &&
                     t.at("category") == static_cast<int>(RuleCategory::SKILL_BAN) &&
                     t.at("expired") == false;
          }), "full state exposes the active Starsea seal");
}

void attribute_window(const ElfPet& russ, const ElfPet& fire, const ElfPet& water, int bearer) {
    // Mirror seats and make the bearer act in each hand. Both parties submit real skills.
    const int owner = 1 - bearer;
    auto holder = fire;
    holder.numericalProperties[NumericalPropertyIndex::SPEED] = bearer == 0 ? 700 : 100;
    ScenarioBattle battle(bearer == 0 ? party(holder, water) : party(russ, water),
                          bearer == 0 ? party(russ, water) : party(holder, water));
    auto& ctx = battle.ctx();
    battle.start();
    check_display(battle, bearer);
    for (int round = 0; round < 4; ++round) {
        CHECK_EQ(ctx.roundCount, round, "observing the intended round");
        CHECK_EQ(starsea(ctx, bearer), round < 3, "pre-battle seal occupies rounds 1 through 3");
        CHECK(!starsea(ctx, owner), "only the natural enemy receives the entry mark");
        int selected = kAttribute;
        int executed = kAttribute;
        if (round == 1 || round == 2) {
            // Exercise the real pending replacement path in both directions, not a type-view edit.
            selected = round == 1 ? kAttack : kAttribute;
            executed = round == 1 ? kAttribute : kAttack;
            ctx.pending_skill_replacement[bearer] = {true, bearer, executed};
        }
        const Choice holder_move = skill(selected);
        const Choice russ_move = skill(kAttribute);
        submit(battle, bearer == 0 ? holder_move : russ_move, bearer == 0 ? russ_move : holder_move);
        CHECK_EQ(ctx.preemptive_right, PreemptiveRight::SEER_ROBOT_1,
                 "holder is first in the left mirror and second in the right mirror");
        const bool blocked = round < 3 && executed == kAttribute;
        CHECK_EQ(ctx.ws.skill_exec_result[bearer], blocked ? SkillExecResult::SKILL_INVALID
                                                          : SkillExecResult::HIT,
                 "seal invalidates the whole actual attribute skill, never an attack");
        CHECK_EQ(ctx.ability_levels[bearer][0], round == 3 ? 1 : 0,
                 "DB Calm Mind's attack boost occurs only after the seal expires");
    }
}

void first_attack(const ElfPet& russ, const ElfPet& water) {
    std::vector<BattleEvent> events;
    ScenarioBattle battle(party(russ, water), party(water, russ));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    CHECK(!starsea(ctx, 1), "water is neutral to Russ at entry");
    submit(battle, skill(kAttribute));
    CHECK(!starsea(ctx, 1), "actual attribute use does not mark");

    submit(battle, skill(kAttack), skill(kAttribute), true);
    step_to(battle, State::BATTLE_FIRST_ACTION_START);
    ctx.cannot_act_round[0] = true;  // An attack selection that is prevented from executing.
    battle.drive();
    CHECK(!starsea(ctx, 1), "selection without actual skill use does not mark");

    events.clear();
    submit(battle, skill(kAttack), skill(kAttribute), true);
    step_to(battle, State::BATTLE_FIRST_AFTER_ACTION);
    const auto hits = damage_to(events, 1);
    REQUIRE(hits.size() == 1 && hits.front().amount > 0);
    CHECK_EQ(hits.front().damage_kind, static_cast<int>(DamageKind::NORMAL), "first hit was real red damage");
    CHECK(!starsea(ctx, 1), "does not mark or charge bonus damage before AFTER_ACTION");
    battle.step();
    CHECK(starsea(ctx, 1), "actual attack use marks exactly at AFTER_ACTION");
    battle.drive();
    CHECK_EQ(ctx.ws.skill_exec_result[1], SkillExecResult::SKILL_INVALID,
             "same-round second mover is already sealed");
    CHECK(starsea(ctx, 1), "mark remains in the first subsequent round");
    submit(battle);
    CHECK(starsea(ctx, 1), "mark remains in the second subsequent round");
    submit(battle);
    CHECK(!starsea(ctx, 1), "applying round was the first of exactly three");
}

void miss_or_invalid_refresh(ElfPet russ, const ElfPet& water, bool miss) {
    if (miss) {
        russ.skills[kAttack].must_hit = 0;
        russ.skills[kAttack].accuracy = 0;
    }
    std::vector<BattleEvent> events;
    // Russ is side 1 and slower than the other acting pet: also test SECOND_AFTER_ACTION.
    auto slow_russ = russ;
    slow_russ.numericalProperties[NumericalPropertyIndex::SPEED] = 100;
    ScenarioBattle battle(party(water, russ), party(slow_russ, water));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    for (int round = 0; round < 2; ++round) {
        events.clear();
        const int seal = miss ? 0 : seal_skill(&ctx, 0, 1, kProbe, false, true, 1);
        CHECK(miss || seal > 0, "install a real attack invalidation for the invalid-use leg");
        submit(battle, skill(kAttribute), skill(kAttack), true);
        step_to(battle, State::BATTLE_SECOND_AFTER_ACTION);
        CHECK_EQ(ctx.ws.skill_exec_result[1], SkillExecResult::SKILL_INVALID, "attack missed or was sealed");
        CHECK(damage_to(events, 0).empty(), "unsuccessful attack did not land any red damage");
        CHECK_EQ(starsea(ctx, 0), round != 0, "unsuccessful use still waits for AFTER_ACTION");
        battle.step();
        CHECK(starsea(ctx, 0), "miss and invalid still count as uses for applying or refreshing Starsea");
        battle.drive();
    }
    submit(battle);
    CHECK(starsea(ctx, 0), "refresh extends to round four, past the original window");
    submit(battle);
    CHECK(!starsea(ctx, 0), "refreshed mark expires after three rounds, including the refresh round");
}

void entry_and_switches(const ElfPet& russ, const ElfPet& fire, const ElfPet& water) {
    {
        ScenarioBattle battle(party(russ, water), party(fire, water));
        auto& ctx = battle.ctx();
        battle.start();
        REQUIRE(starsea(ctx, 1));
        REQUIRE(ctx.rule_center_.grant_switch_lock(0, kProbe, 1, 2, ctx.roundCount) > 0);
        REQUIRE(ctx.rule_center_.is_switch_locked(1, ctx.roundCount));
        CHECK_EQ(break_round_effects(&ctx, 1), BreakResult::SUCCESS, "break really clears a round rule");
        CHECK(!ctx.rule_center_.is_switch_locked(1, ctx.roundCount), "the break removed a real round rule");
        CHECK(starsea(ctx, 1), "the same break does not remove Starsea");
        submit(battle, swap_to(1));
        CHECK_EQ(ctx.getPet(0).id, water.id, "Russ switched off stage");
        CHECK(starsea(ctx, 1), "Russ leaving his own side does not remove the other pet's mark");
        submit(battle, swap_to(0));
        CHECK_EQ(ctx.getPet(0).id, kRuss, "Russ entered the stage again");
        submit(battle);
        CHECK(starsea(ctx, 1), "reentry against the natural enemy refreshes beyond the opening window");
    }
    {
        ScenarioBattle battle(party(russ, water), party(fire, water));
        auto& ctx = battle.ctx();
        battle.start();
        REQUIRE(starsea(ctx, 1));
        submit(battle, {}, swap_to(1));
        CHECK_EQ(ctx.getPet(1).id, water.id, "bearer switched off stage");
        CHECK(!starsea(ctx, 1), "mark is not inherited by the incoming pet");
        submit(battle, {}, swap_to(0));
        CHECK_EQ(ctx.getPet(1).id, fire.id, "the old bearer returns during its former window");
        CHECK(!starsea(ctx, 1), "switching the bearer out removed the mark, rather than hiding it");
    }
}

void shield_damage(const ElfPet& russ, const ElfPet& fire, const ElfPet& water) {
    std::vector<BattleEvent> events;
    ScenarioBattle battle(party(russ, water), party(fire, water));
    auto& ctx = battle.ctx();
    ctx.event_center_.set_delivery_sink(&events);
    battle.start();
    constexpr int kPartial = 21;
    for (int shield : {kPartial, 10000}) {
        events.clear();
        const int hp = ctx.getPet(1).hp();
        ctx.getPet(1).shield_bank_.add(0, shield, kProbe, 0);
        submit(battle, skill(kAttack));
        const auto hits = damage_to(events, 1);
        if (shield == kPartial) {
            REQUIRE(hits.size() == 2 && hits[0].amount > 1);
            CHECK_EQ(hits[0].damage_kind, static_cast<int>(DamageKind::NORMAL), "red damage landed");
            CHECK_EQ(hits[0].amount, ctx.resolvedDamage.final - kPartial, "red is measured after the shield");
            check_hit(hits[1], 0, DamageKind::PERCENT_VALUE, hits[0].amount / 2);
            CHECK_EQ(hp - ctx.getPet(1).hp(), hits[0].amount + hits[1].amount, "one red and one pink hit");
        } else {
            CHECK(hits.empty(), "fully absorbed red causes no Starsea damage");
            CHECK_EQ(ctx.getPet(1).hp(), hp, "shield protected all HP");
            CHECK(ctx.getPet(1).shield_bank_.quantity_of(kProbe) < shield, "shield absorbed a real hit");
        }
        CHECK(starsea(ctx, 1), "non-grass Russ does not consume the mark on damage");
    }
}

std::vector<BattleEvent> tape_events(const BattleContext& ctx, EventType type) {
    std::vector<BattleEvent> events;
    for (const auto& sample : ctx.tape_.samples()) {
        std::copy_if(sample.events.begin(), sample.events.end(), std::back_inserter(events),
                     [=](const BattleEvent& e) { return e.type == type; });
    }
    return events;
}

int grass_consumes(const ElfPet& russ, const ElfPet& grass, const ElfPet& water,
                   int lethal_hp = 0, bool rescue_pink = false) {
    int pink_calls = 0;
    ScenarioBattle battle(party(russ, grass), party(water, grass));
    auto& ctx = battle.ctx();
    battle.start();
    submit(battle, skill(kAttack));
    REQUIRE(starsea(ctx, 1));
    submit(battle, swap_to(1));
    CHECK_EQ(ctx.getPet(0).id, grass.id, "the opposing pet is now the grass reserve, not Russ");
    CHECK(starsea(ctx, 1), "Starsea persists after Russ switched out");
    REQUIRE(ctx.rule_center_.grant_skill_ban(0, kProbe, 1, 4, ctx.roundCount, EffectScope::TEAM) > 0);

    // Use Tackle (Normal), not a Grass move: the current attacker's own type controls consumption.
    constexpr int kTackle = 2;
    ctx.getPet(0).skills[kTackle].must_hit = 1;
    submit(battle, skill(kTackle), {}, true);
    step_to(battle, State::BATTLE_SECOND_ATTACK_DAMAGE);
    ctx.register_pink_damage_effect(PinkDamagePhase::FINAL, 1, [&](BattleContext* c, int) {
        ++pink_calls;
        CHECK(starsea(*c, 1), "Starsea is still active at the end of pink resolution");
    });
    ctx.event_center_.register_watcher(EventType::EVENT_TAKE_DAMAGE, 1, ctx.roundCount, 1, false,
        [](BattleContext* c, const BattleEvent& e) {
            if (e.damage_kind == static_cast<int>(DamageKind::TRUE_DMG)) {
                CHECK(!starsea(*c, 1), "true follow-up is delivered after Starsea is consumed");
            }
        }, WatcherScope::ON_STAGE, ctx.watcher_valid_id[1], kProbe);
    if (lethal_hp != 0) {
        ctx.getPet(1).hp() = lethal_hp;
    }
    const int hp = ctx.getPet(1).hp();
    const EventStageIdentity bearer{ctx.on_stage[1], ctx.watcher_valid_id[1]};
    if (rescue_pink) {
        ctx.register_lethal_damage_hook(1, bearer.slot, kProbe,
            [](BattleContext* c, const LethalDamageNotice& hit) {
                if (hit.kind == DamageKind::PERCENT_VALUE) {
                    CHECK(starsea(*c, hit.side), "Starsea survives even the pink hit's lethal checkpoint");
                    c->getPet(hit.side).hp() = 1;  // Fixture rescue, synchronous with pink landing.
                } else {
                    CHECK_EQ(hit.kind, DamageKind::TRUE_DMG, "only the true follow-up can kill after the rescue");
                    CHECK(!starsea(*c, hit.side), "Starsea is already consumed at true damage settlement");
                }
            });
    }
    ctx.enable_tape(true);
    ctx.seed_rng(9120);  // At the actual damage roll; keep the red equal across cases.
    battle.step();
    const bool fell_to_pink = lethal_hp && !rescue_pink;
    const auto hits = damage_to(tape_events(ctx, EventType::EVENT_TAKE_DAMAGE), 1);
    REQUIRE(hits.size() == (fell_to_pink ? 2U : 3U) && hits[0].amount > 1);
    const int red = hits[0].amount;
    check_hit(hits[0], 0, DamageKind::NORMAL, red);
    check_hit(hits[1], 0, DamageKind::PERCENT_VALUE, red / 2);
    CHECK_EQ(pink_calls, 1, "one pink settlement per actual red hit");
    CHECK(!starsea(ctx, 1), "grass consumes this mark before it could expire naturally");
    CHECK(has_ban(ctx, 1, kProbe) && ctx.rule_center_.is_skill_ban(1, ctx.roundCount),
          "consumption leaves the independent SKILL_BAN intact");
    if (lethal_hp == 0) {
        check_hit(hits[2], 0, DamageKind::TRUE_DMG, red);
        CHECK_EQ(hp - ctx.getPet(1).hp(), red + red / 2 + red, "no recursive Starsea damage");
    } else {
        CHECK_EQ(ctx.getPet(1).hp(), 0, "the unrescued pink hit or the true follow-up defeats the bearer");
        battle.drive();  // Include formal death settlement, not just the attack state.
        const auto packets = tape_events(ctx, EventType::EVENT_DAMAGE_PACKET);
        if (rescue_pink) {
            check_hit(hits[2], 0, DamageKind::TRUE_DMG, 1);
            CHECK(packets.empty(), "a synchronous pink rescue lets true damage land instead of leaving a packet");
        } else {
            REQUIRE(packets.size() == 1);
            check_hit(packets.front(), 0, DamageKind::TRUE_DMG, 0);
            CHECK_EQ(packets.front().nominal_amount, red, "tape retains the full attempted true damage");
            CHECK_EQ(packets.front().target, 1, "packet is addressed to the bearer");
            CHECK(packets.front().target_stage == bearer, "packet retains the defeated bearer's slot and epoch");
        }
        CHECK_EQ(tape_events(ctx, EventType::EVENT_TAKE_DAMAGE).size(), hits.size(),
                 "no extra actual damage events during death settlement");
        const auto exhaustions = tape_events(ctx, EventType::EVENT_HP_EXHAUSTED);
        REQUIRE(exhaustions.size() == 1);
        const auto killing_kind = rescue_pink ? DamageKind::TRUE_DMG : DamageKind::PERCENT_VALUE;
        CHECK_EQ(exhaustions.front().damage_kind, static_cast<int>(killing_kind),
                 "only the unrescued hit exhausts HP");
        const auto deaths = tape_events(ctx, EventType::EVENT_DEATH);
        REQUIRE(deaths.size() == 1);
        CHECK(deaths.front().actor == 0 && deaths.front().target == 1 && deaths.front().slot == bearer.slot,
              "one formal death for the defeated bearer, credited to the attacker");
    }
    return red;
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    const auto russ = load_pet(kRuss, {11011, 20010, 11008, 37387, 37381}, 500);
    const auto grass = load_pet(3, {10003, 20001, 10001, 10002, 20008}, 300);
    const auto fire = load_pet(9, {10006, 20014, 10007, 10028, 10035}, 300);
    const auto water = load_pet(6, {10004, 20010, 10018, 10024, 10046}, 400);
    CHECK_EQ(russ.soulMark.id, kStarsea, "factory selected real 2236");
    CHECK_EQ(russ.soulMark.monster_id, kRuss, "factory matched the exact DB host");
    attribute_window(russ, fire, water, 0);
    attribute_window(russ, fire, water, 1);
    first_attack(russ, water);
    miss_or_invalid_refresh(russ, water, true);
    miss_or_invalid_refresh(russ, water, false);
    entry_and_switches(russ, fire, water);
    shield_damage(russ, fire, water);
    const int red = grass_consumes(russ, grass, water);
    (void)grass_consumes(russ, grass, water, red + red / 2);
    (void)grass_consumes(russ, grass, water, red + red / 2, /*rescue_pink=*/true);
}
