// Effect 411: SQLite move 34167, complete native HIT chain [48,411] /
// [3,20,10,40]. Scenario_1440 T1442 and j_notdefeat_pink.cpp establish the
// current-HP, pre-red FIXED segment and the native owner/move ramp counters.
#include "clone_audit_stored_checkpoint.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 34167;
constexpr int kPlain = 10037;
constexpr int kMaxHp = 5800;
constexpr int kStartingHp = 4203;
constexpr int k411UsesKeyBase = 990158100;
constexpr int k411PctAuditBase = 990158200;
constexpr int kUses = k411UsesKeyBase + kOwner * 40000 + kMove % 40000;
constexpr int kPct = k411PctAuditBase + kOwner;
constexpr unsigned int kSeed = 1234u;
constexpr std::array<int, 4> kPcts{20, 30, 40, 40};
constexpr std::array<int, 4> kAccuracyTickets{38, 78, 41, 70};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove, kPlain, kPlain, kPlain, kPlain}, 200, 110, kMaxHp);
    auto foe = scenario::make_pet(2, "audit opponent", {kPlain, kPlain, kPlain, kPlain, kPlain}, 100, 90, kMaxHp);
    foe.hp() = kStartingHp;  // Distinguish current HP from max HP even on the first cast.
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.power == 150 &&
              skill.accuracy == 98 && !skill.must_hit && skill.maxPP == 5 &&
              skill.critical_strike_rate == 0 && skill.carryEffects.empty(),
          "the real 34167 keeps all of its original move properties");
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit != branches.end() && hit->second.size() == 2,
          "the complete DB HIT chain contains 48 followed by 411");
    const auto clause = [&](int index, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[index];
        const auto& effect = node.effect;
        const auto& args = effect.args.owned_int_args;
        CHECK(node.registerState == State::BATTLE_FIRST_SKILL_EFFECT && effect.id == id &&
                  EffectFactory::is_clone_audited(effect) && !Skills::is_parsed_unit_effect(effect) &&
                  effect.left_round == 0 && !effect.args.extra && args.size() == payload.size() + 2 &&
                  std::equal(payload.begin(), payload.end(), args.begin() + 2),
              "the complete carrier executes native clause " << id << " with the original payload");
    };
    clause(0, 48, {3});
    clause(1, 411, {20, 10, 40});
    const auto& selected = skill.selection_effects();
    CHECK(selected.size() == 1 && Skills::is_base_priority_effect(selected.front().effect),
          "only base priority is present in the select-skill phase");
}

void check_ints(const BattleContext& ctx, int uses, int pct) {
    CHECK(battle_int_slot(ctx, kUses) == std::optional<int>{uses}, "411 stored the exact owner/move use count");
    CHECK(battle_int_slot(ctx, kPct) == std::optional<int>{pct}, "411 stored the exact advertised percent");
    CHECK_EQ(ctx.plugin_storage.size(), 2u, "the only battle storage is the two typed 411 slots");
}

void check_ancient_ward(const BattleContext& ctx, int round) {
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [&](const RuleTicket& t) {
        return t.category == RuleCategory::IMMUNE && t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
               t.target == kOwner && t.source_effect_id == 48 && t.tier == static_cast<int>(ImmunityTier::Ancient) &&
               t.register_round == round && t.remaining_rounds == 3 && !ctx.rule_center_.is_expired(t, ctx.roundCount);
    }), "34167 also applies/refreshes its original 48 Ancient ward");
}

void check_damage(const BattleContext& ctx, std::size_t begin, int hp_before, int pct) {
    const int expected_pink = hp_before * pct / 100;
    int pink_events = 0;
    int fixed_events = 0;
    int red_events = 0;
    int red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.target != kFoe) continue;
            if (e.type == EventType::EVENT_TAKE_PINK_DAMAGE) {
                ++pink_events;
                CHECK(e.actor == kOwner && e.amount == expected_pink && red_events == 0 &&
                          e.state == static_cast<int>(State::BATTLE_FIRST_SKILL_EFFECT),
                      "pink is the current-HP product at skill effect timing, before any red damage");
            }
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::FIXED)) {
                ++fixed_events;
                CHECK(e.actor == kOwner && e.amount == expected_pink && red_events == 0,
                      "the FIXED landed-damage event reports the same independently calculated amount");
            } else {
                ++red_events;
                CHECK(e.actor == kOwner && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                          e.amount > 0 && e.state == static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE) &&
                          pink_events == 1 && fixed_events == 1,
                      "one distinct, positive red segment lands after the FIXED segment");
                red += e.amount;
            }
        }
    }
    CHECK_EQ(pink_events, 1, "one specific pink event per use");
    CHECK_EQ(fixed_events, 1, "one generic FIXED damage event per use");
    CHECK_EQ(red_events, 1, "one generic NORMAL damage event per use");
    CHECK(expected_pink > 0 && expected_pink != kMaxHp * pct / 100 &&
              expected_pink != (hp_before - red) * pct / 100,
          "the fixture distinguishes current HP from both maximum HP and post-red HP");
    CHECK_EQ(ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp(), hp_before - expected_pink - red, "HP loss reconciles the red and pink ledgers");
}

void cast(auto& battle, std::size_t index, auto&& advance) {
    const auto& ctx = battle.context();
    const int round = ctx.roundCount;
    const int pp = ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].skills[0].pp;
    const int hp = ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp();
    const auto begin = ctx.tape_.samples().size();
    auto rng = ctx.rng();
    const int ticket = rng.next() % 100;
    CHECK(ticket == kAccuracyTickets[index] && ticket < 98, "the natural accuracy draw hits without changing 34167");
    rng.next();  // One ordinary red variance draw; 48 and 411 draw nothing.
    advance(kOwner, Action::SelectSkill);
    advance(kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "one real cast completed one round");
    CHECK_EQ(ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].skills[0].pp, pp - 1, "the complete attack spent PP");
    CHECK(ctx.rng().state() == rng.state() && ctx.rng().draw_count() == rng.draw_count(),
          "the natural carrier consumed only accuracy and red variance");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kMove;
    }), 1, "the whole original carrier was used");
    check_ints(ctx, static_cast<int>(index) + 1, kPcts[index]);
    check_damage(ctx, begin, hp, kPcts[index]);
    check_ancient_ward(ctx, round);
}

void first_cast(Source& battle) {
    const auto& ctx = battle.context();
    check_carrier(ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].skills[0]);
    CHECK_EQ(ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp(), kStartingHp, "start below max HP without writing battle state");
    CHECK(!battle_int_slot(ctx, kUses) && !battle_int_slot(ctx, kPct), "neither 411 slot exists before the first cast");
    cast(battle, 0, [&](int side, Action action) { submit(battle, side, action); });
}

void test_ramp() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    first_cast(mother);
    first_cast(direct);
    const auto& ctx = mother.context();
    const StoredCheckpoint parked(ctx);
    parked.matches(direct.context(), "independent same-seed FSM at the first post-411 decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(battle_int_slot(replay, kUses) == std::optional<int>{1},
          "411 clone materialized the exact nonzero per-skill use count in plugin_storage");
    CHECK(battle_int_slot(replay, kPct) == std::optional<int>{20},
          "411 clone materialized the exact nonzero percentage audit slot in plugin_storage");
    parked.matches(replay, "the fork retained the types and values of both real 411 slots");
    const auto displayed = nlohmann::json::parse(replay.getFullStateJson()).at("storage").at("battle");
    for (int key : {kUses, kPct}) {
        CHECK(std::ranges::any_of(displayed, [key](const auto& e) { return e.at("key") == key; }),
              "fullstate exposes the original 411 storage slot even without a display registration");
    }

    auto sibling = mother.clone();
    const auto& divergent = sibling->context();
    const auto sibling_begin = divergent.tape_.samples().size();
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(divergent);
    CHECK(divergent.seerRobot[kFoe].elfPets[divergent.on_stage[kFoe]].hp() < ctx.seerRobot[kFoe].elfPets[ctx.on_stage[kFoe]].hp(), "the sibling actually landed a different attack");
    CHECK_EQ(count_events(divergent, sibling_begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_PINK_DAMAGE;
    }), 0, "the divergent plain attack did not execute 411");
    check_ints(divergent, 1, 20);
    parked.matches(ctx, "sibling inputs left the mother parked");
    parked.matches(replay, "sibling inputs left the replay fork parked");
    const StoredCheckpoint sibling_parked(divergent);

    for (std::size_t index = 1; index < kPcts.size(); ++index) {
        cast(*fork, index, [&](int side, Action action) {
            const StoredCheckpoint before(direct.context());
            submit(*fork, side, action);
            before.matches(direct.context(), "clone input did not advance the independent FSM");
            submit(direct, side, action);
            StoredCheckpoint(direct.context()).matches(replay, "same-seed direct play matches the fork after each input");
            parked.matches(ctx, "replaying the ramp left the mother parked");
            sibling_parked.matches(divergent, "replaying the ramp left the plain-attack sibling parked");
        });
        fresh_decision(direct.context());
        check_ints(direct.context(), static_cast<int>(index) + 1, kPcts[index]);
    }
    check_ints(replay, 4, 40);
    check_ints(ctx, 1, 20);
    check_ints(divergent, 1, 20);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ramp();
}
