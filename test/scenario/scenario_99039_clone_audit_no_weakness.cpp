// Effect 760: complete SQLite move 17514 has [760,411] / [10,5,30].
// The live 760 registration in shengguang_gelaorui_skills.cpp sets ws.no_weakness;
// the damage formula clamps the loaded light-vs-steel cell (0.5) to neutral (1).
// The simultaneous native 411 still lands a FIXED segment and keeps its ramp.
#include "clone_audit_stored_checkpoint.h"

#include <numerical-calculation/calculation.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 17514;
constexpr int kPlainLight = 10635;
constexpr int kBasic = 10037;
constexpr int kLight = 12;
constexpr int kSteel = 6;
constexpr int kWater = 2;
constexpr int kDark = 13;
constexpr int kSpecialAttack = 125;
constexpr int kSpecialDefense = 100;
constexpr int kMaxHp = 6400;
constexpr int kStartingHp = 4403;
constexpr int k411UsesKeyBase = 990158100;
constexpr int k411PctAuditBase = 990158200;
constexpr int kUses = k411UsesKeyBase + kOwner * 40000 + kMove % 40000;
constexpr int kPct = k411PctAuditBase + kOwner;
constexpr unsigned int kSeed = 1234u;
constexpr std::array<int, 3> kPercents{10, 15, 20};
constexpr std::array<int, 3> kVariance{245, 218, 226};

std::array<SeerRobot, 2> fixture(int target_element) {
    const auto owner = scenario::make_pet(1, "audit caster",
        {kMove, kPlainLight, kBasic, kBasic, kBasic}, 200, kSpecialAttack, kMaxHp);
    auto foe = scenario::make_pet(2, "audit opponent",
        {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 90, kMaxHp);
    foe.elementalAttributes[0] = target_element;
    foe.hp() = kStartingHp;
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.element[0] == kLight &&
              skill.element[1] == 0 && skill.power == 160 && skill.accuracy == 95 && skill.must_hit &&
              skill.maxPP == 5 && skill.critical_strike_rate == 0 && skill.carryEffects.empty(),
          "17514 retains its original sure-hit light attack properties");
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit != branches.end() && hit->second.size() == 2,
          "the full HIT chain is 760 followed by 411");
    const auto clause = [&](int index, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[index];
        const auto& effect = node.effect;
        const auto& args = effect.args.owned_int_args;
        CHECK(node.registerState == State::BATTLE_FIRST_SKILL_EFFECT && effect.id == id &&
                  EffectFactory::is_clone_audited(effect) && !Skills::is_parsed_unit_effect(effect) &&
                  effect.left_round == 0 && !effect.args.extra && args.size() == payload.size() + 2 &&
                  std::equal(payload.begin(), payload.end(), args.begin() + 2),
              "use the winning audited native clause with its original payload: " << id);
    };
    clause(0, 760, {});
    clause(1, 411, {10, 5, 30});
    const auto& selected = skill.selection_effects();
    CHECK(selected.size() == 1 && Skills::is_base_priority_effect(selected.front().effect),
          "only original base priority is present in the selection phase");
}

void check_411(const BattleContext& ctx, int uses, int percent) {
    CHECK(battle_int_slot(ctx, kUses) == std::optional<int>{uses}, "17514 preserves 411's side/move use counter");
    CHECK(battle_int_slot(ctx, kPct) == std::optional<int>{percent}, "17514 preserves 411's exact percentage audit slot");
    CHECK_EQ(ctx.plugin_storage.size(), 2u, "only the two expected typed 411 slots exist");
}

int formula_red(int power, double multiplier, int variance) {
    // The fixture has no STAB, crit, levels, combo, or damage modifications.
    const double unvaried = (0.84 * kSpecialAttack / kSpecialDefense * power + 2) * multiplier;
    return static_cast<int>(unvaried * variance / 255);
}

void check_damage(const BattleContext& ctx, std::size_t begin, int move, int hp_before, int pink, int red) {
    int pink_events = 0;
    int fixed_events = 0;
    int red_events = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.target != kFoe) continue;
            if (e.type == EventType::EVENT_TAKE_PINK_DAMAGE) {
                ++pink_events;
                CHECK(pink > 0 && e.actor == kOwner && e.amount == pink && red_events == 0 &&
                          e.state == static_cast<int>(State::BATTLE_FIRST_SKILL_EFFECT),
                      "411's current-HP segment lands at skill-effect timing before red damage");
            }
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::FIXED)) {
                ++fixed_events;
                CHECK(pink > 0 && e.actor == kOwner && e.amount == pink && red_events == 0,
                      "the generic FIXED event carries the same 411 amount without any restraint multiplier");
            } else {
                ++red_events;
                CHECK(e.actor == kOwner && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                          e.amount == red && e.state == static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE) &&
                          fixed_events == (pink > 0 ? 1 : 0),
                      "landed red damage matches the seeded formula at the expected restraint");
            }
        }
    }
    CHECK_EQ(count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == move;
    }), 1, "the expected original DB skill was used exactly once");
    CHECK_EQ(pink_events, pink > 0 ? 1 : 0, "only the 411 carrier deals pink damage");
    CHECK_EQ(fixed_events, pink > 0 ? 1 : 0, "the FIXED ledger has one entry only for 411");
    CHECK_EQ(red_events, 1, "exactly one red segment lands in each fixture round");
    CHECK_EQ(ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp(), hp_before - pink - red, "HP loss reconciles the isolated red and pink segments");
}

void check_actual_elements(const BattleContext& ctx, int target_element, double raw_multiplier) {
    CHECK(ctx.ws.skill_element_view[kOwner][0] == kLight && ctx.ws.skill_element_view[kOwner][1] == 0 &&
              ctx.ws.view_elementalAttributes[kFoe][0] == target_element && ctx.ws.view_elementalAttributes[kFoe][1] == 0,
          "the damage pipeline actually used light versus the fixture's real target element");
    CHECK(Calculation::calculateRestraintMultiples(ctx.ws.skill_element_view[kOwner],
              ctx.ws.view_elementalAttributes[kFoe]) == raw_multiplier && ctx.ws.restraint_view[kOwner] == -1.0,
          "the real element matrix gives the declared multiplier without an override");
    CHECK(!Calculation::involve(ctx.ws.view_elementalAttributes[kOwner], ctx.ws.skill_element_view[kOwner]),
          "the fixture does not accidentally add a light STAB multiplier");
}

int cast(auto& battle, std::size_t index, int target_element, double raw_multiplier, auto&& advance) {
    const auto& ctx = battle.context();
    const int hp = ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp();
    const int pp = ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].skills[0].pp;
    const int round = ctx.roundCount;
    const auto begin = ctx.tape_.samples().size();
    auto rng = ctx.rng();
    const int variance = 217 + rng.next() % 39;
    CHECK_EQ(variance, kVariance[index], "the default seeded red variance is known before this cast");
    advance(kOwner, Action::SelectSkill);
    advance(kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the cast completed a real round");
    CHECK_EQ(ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].skills[0].pp, pp - 1, "17514 spent one PP");
    CHECK(ctx.rng().state() == rng.state() && ctx.rng().draw_count() == rng.draw_count(),
          "17514's 760 and 411 clauses do not add RNG draws to the sure-hit attack");
    check_actual_elements(ctx, target_element, raw_multiplier);
    CHECK(ctx.ws.no_weakness[kOwner] && !ctx.ws.no_weakness[kFoe], "760 sets only the acting side's no-weakness flag");
    const int red = formula_red(160, std::max(1.0, raw_multiplier), variance);
    const int pct = kPercents[index];
    const int pink = hp * pct / 100;
    CHECK(pink > 0 && pink != kMaxHp * pct / 100 && pink != (hp - red) * pct / 100,
          "411 uses pre-red current HP, not max HP or the HP after red damage");
    check_damage(ctx, begin, kMove, hp, pink, red);
    check_411(ctx, static_cast<int>(index) + 1, pct);
    return red;
}

int first_cast(Source& source, int target_element, double raw_multiplier) {
    const auto& ctx = source.context();
    check_carrier(ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].skills[0]);
    CHECK(!ctx.ws.no_weakness[kOwner] && !battle_int_slot(ctx, kUses) && !battle_int_slot(ctx, kPct),
          "the decision initially has no 760 flag or 411 counters");
    CHECK_EQ(ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp(), kStartingHp, "the foe starts below its maximum HP");
    return cast(source, 0, target_element, raw_multiplier,
                [&](int side, Action action) { submit(source, side, action); });
}

void test_no_weakness() {
    Source mother(fixture(kSteel), kSeed);
    Source direct(fixture(kSteel), kSeed);
    const int steel_red = first_cast(mother, kSteel, 0.5);
    CHECK_EQ(first_cast(direct, kSteel, 0.5), steel_red, "independent same-seed steel battle landed the same red segment");
    const auto& ctx = mother.context();
    const StoredCheckpoint parked(ctx);
    parked.matches(direct.context(), "independent same-seed decision after a weak matchup was clamped");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(replay.ws.no_weakness[kOwner] && !replay.ws.no_weakness[kFoe],
          "760 clone materialized the nondefault ws.no_weakness flag at the decision");
    check_411(replay, 1, 10);
    parked.matches(replay, "clone preserves the post-760 decision and the companion 411 storage");

    Source neutral(fixture(kWater), kSeed);
    CHECK_EQ(first_cast(neutral, kWater, 1.0), steel_red,
             "real light-vs-steel 17514 deals the same red damage as light-vs-water at the same draw");
    Source strong(fixture(kDark), kSeed);
    CHECK(first_cast(strong, kDark, 2.0) > steel_red, "760 does not flatten a genuinely strong matchup to 1");
    CHECK(steel_red > formula_red(160, 0.5, kVariance[0]), "the steel match did not retain a weak red segment");

    auto sibling = mother.clone();
    const auto& divergent = sibling->context();
    const auto& plain = divergent.seerRobot[kOwner].elfPets[divergent.on_stage[kOwner]].skills[1];
    CHECK(plain.id == kPlainLight && plain.power == 145 && plain.must_hit && plain.type == SkillType::Special &&
              plain.element[0] == kLight && plain.effectBranches().empty() && plain.carryEffects.empty(),
          "use a real effect-free same-element attack for the divergent, unclamped control");
    const int hp = divergent.seerRobot[kFoe].elfPets[divergent.on_stage[kFoe]].hp();
    const int pp = plain.pp;
    const int carrier_pp = divergent.seerRobot[kOwner].elfPets[divergent.on_stage[kOwner]].skills[0].pp;
    const auto begin = divergent.tape_.samples().size();
    auto rng = divergent.rng();
    const int variance = 217 + rng.next() % 39;
    CHECK_EQ(variance, kVariance[1], "the sibling starts at the same next variance ticket as the replay");
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(divergent);
    CHECK(!divergent.ws.no_weakness[kOwner], "the previous 760 flag does not leak through round-start reset");
    CHECK_EQ(plain.pp, pp - 1, "the plain light attack spent one use");
    CHECK_EQ(divergent.seerRobot[kOwner].elfPets[divergent.on_stage[kOwner]].skills[0].pp, carrier_pp, "the sibling did not consume 17514 PP");
    CHECK(divergent.rng().state() == rng.state() && divergent.rng().draw_count() == rng.draw_count(),
          "the plain attack also consumes only variance");
    check_actual_elements(divergent, kSteel, 0.5);
    check_damage(divergent, begin, kPlainLight, hp, 0, formula_red(145, 0.5, variance));
    check_411(divergent, 1, 10);
    parked.matches(ctx, "the divergent attack did not advance the parked source");
    parked.matches(replay, "the divergent attack did not advance the replay fork");
    CHECK(ctx.ws.no_weakness[kOwner] && replay.ws.no_weakness[kOwner],
          "only the divergent branch reset the old 760 flag");
    const StoredCheckpoint sibling_parked(divergent);

    for (std::size_t index = 1; index < kPercents.size(); ++index) {
        cast(*fork, index, kSteel, 0.5, [&](int side, Action action) {
            const StoredCheckpoint before(direct.context());
            submit(*fork, side, action);
            before.matches(direct.context(), "clone input did not advance the independent FSM");
            submit(direct, side, action);
            StoredCheckpoint(direct.context()).matches(replay, "full replay matches the independent FSM after each input");
            CHECK(replay.ws.no_weakness[kOwner] == direct.context().ws.no_weakness[kOwner] &&
                      replay.ws.no_weakness[kFoe] == direct.context().ws.no_weakness[kFoe],
                  "both raw 760 workspace flags match direct play after each input");
            parked.matches(ctx, "replay inputs do not change the mother");
            sibling_parked.matches(divergent, "replay inputs do not change the plain-attack sibling");
        });
        fresh_decision(direct.context());
    }
    CHECK(ctx.ws.no_weakness[kOwner] && !divergent.ws.no_weakness[kOwner], "the mother and sibling retain different flags");
    check_411(replay, 3, 20);
    check_411(ctx, 1, 10);
    check_411(divergent, 1, 10);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_no_weakness();
}
