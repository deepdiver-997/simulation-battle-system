// Effect 683: SQLite move 16925, complete native chain [683] / [70,100].
// heal_drain.cpp draws the inclusive FIXED amount before red damage variance.
// As in scenario_99010, one native red immunity preserves the FIXED record at
// a real decision. Replay the next two rolls against an independent seeded FSM.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kMove = 16925;
constexpr int kPlainAttack = 10037;
constexpr int kLow = 70;
constexpr int kHigh = 100;
constexpr unsigned int kSeed = 248u;
constexpr std::array<int, 3> kFixedRolls{kLow, kHigh, 93};
constexpr int kFixed = static_cast<int>(DamageKind::FIXED);
constexpr int kNormal = static_cast<int>(DamageKind::NORMAL);
// Unlike effect 29, 683 calls CoreApi::fixed_damage, which has no actor parameter.
constexpr int kUnattributed = -1;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster",
        {kMove, kPlainAttack, kPlainAttack, kPlainAttack, kPlainAttack}, 200, 100, 1600);
    const auto foe = scenario::make_pet(2, "audit opponent",
        {kPlainAttack, kPlainAttack, kPlainAttack, kPlainAttack, kPlainAttack}, 100, 90, 1600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const BattleContext::LastLandedHit& landed_hit(const BattleContext& ctx) {
    return ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
}

void check_carrier(const Skills& skill) {
    const auto& effect = check_native(skill, 683, {kLow, kHigh});
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.power == 140 &&
              skill.accuracy == 95 && skill.must_hit && skill.maxPP == 5 &&
              skill.critical_strike_rate == 0 && skill.carryEffects.empty() &&
              skill.effectBranches().size() == 1 && effect.left_round == 0,
          "retain the original sure-hit attack with its sole one-shot native clause");
}

int check_cast_events(const BattleContext& ctx, std::size_t begin, int amount, bool red_blocked) {
    int pink = 0;
    int fixed = 0;
    int blocked = 0;
    int normal_count = 0;
    int normal = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.target != kFoe) continue;
            if (e.type == EventType::EVENT_TAKE_PINK_DAMAGE) {
                ++pink;
                CHECK(e.actor == kUnattributed && e.amount == amount,
                      "the unattributed pink segment is the exact 683 roll");
            }
            if (e.type == EventType::EVENT_DAMAGE_IMMUNED) {
                ++blocked;
                CHECK(e.actor == kCaster && e.damage_kind == kNormal && e.amount > 0,
                      "only the caster's positive red damage is immuned");
            }
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.damage_kind == kFixed) {
                ++fixed;
                CHECK(e.actor == kUnattributed && e.amount == amount,
                      "generic damage event reports the same unattributed FIXED amount");
            } else {
                ++normal_count;
                CHECK(e.actor == kCaster && e.damage_kind == kNormal && e.amount > 0,
                      "the other landed segment is the caster's positive red damage");
                normal += e.amount;
            }
        }
    }
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kCaster && e.skill_id == kMove;
    }), 1, "the unmodified DB carrier was executed");
    CHECK_EQ(pink, 1, "exactly one pink segment");
    CHECK_EQ(fixed, 1, "exactly one FIXED landed segment");
    CHECK_EQ(blocked, red_blocked ? 1 : 0, "the native red immunity was one-use");
    CHECK_EQ(normal_count, red_blocked ? 0 : 1, "exactly one red segment after the immunity is spent");
    return normal;
}

void check_cast(auto& battle, int cast_index, auto&& advance) {
    auto& ctx = battle.context();
    const auto begin = ctx.tape_.samples().size();
    const int hp = ctx.getPet(kFoe).hp();
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    const int round = ctx.roundCount;
    const int amount = kFixedRolls[cast_index];
    auto expected_rng = ctx.rng();
    // Built-in must-hit and zero crit draw nothing: 683, then red variance.
    CHECK_EQ(kLow + expected_rng.next() % (kHigh - kLow + 1), amount,
             "seed 248 reaches the closed endpoints and then the interior roll");
    expected_rng.next();

    advance(kCaster, Action::SelectSkill);
    advance(kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real cast completed a round");
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 1, "the carrier spent one PP");
    CHECK_EQ(ctx.rng().state(), expected_rng.state(), "683 and red variance consumed exactly the expected stream");
    CHECK_EQ(ctx.rng().draw_count(), expected_rng.draw_count(), "one draw per segment, even when red is immuned");
    const bool red_blocked = cast_index == 0;
    const int red = check_cast_events(ctx, begin, amount, red_blocked);
    CHECK_EQ(ctx.getPet(kFoe).hp(), hp - amount - red, "HP accounts for the FIXED and red segments separately");
    const auto& hit = landed_hit(ctx);
    CHECK(hit.valid && hit.actor == (red_blocked ? kUnattributed : kCaster) &&
              hit.kind == (red_blocked ? kFixed : kNormal) && hit.amount == (red_blocked ? amount : red),
          "last_landed_hit records the last segment that actually landed");
}

void first_cast(Source& battle) {
    auto& ctx = battle.context();
    check_carrier(ctx.getPet(kCaster).skills[0]);
    CHECK(ctx.grant_immunity(kFoe, ImmunityType::DAMAGE, coverage_all(), 0, 0, 0, false,
                             EffectScope::ON_STAGE, 1) > 0,
          "grant exactly one red-only immunity without replacing the carrier");
    check_cast(battle, 0, [&](int side, Action action) { submit(battle, side, action); });
}

void test_random_fixed() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    first_cast(mother);
    first_cast(direct);
    auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent FSM at the first post-cast decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto& copied = landed_hit(replay);
    CHECK(copied.valid && copied.actor == kUnattributed && copied.kind == kFixed && copied.amount == kLow,
          "683 clone materialized the FIXED last_landed_hit and its exact random amount");
    parked.matches(replay, "clone at the real post-683 decision");

    auto sibling = mother.clone();
    submit(*sibling, kCaster, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::Skip);
    auto& divergent = sibling->context();
    fresh_decision(divergent);
    const int sibling_red = ctx.getPet(kFoe).hp() - divergent.getPet(kFoe).hp();
    CHECK(sibling_red > 0 && landed_hit(divergent).valid && landed_hit(divergent).actor == kCaster &&
              landed_hit(divergent).kind == kNormal && landed_hit(divergent).amount == sibling_red,
          "the sibling's different attack replaces only its own FIXED record with red damage");
    CHECK_EQ(divergent.getPet(kCaster).skills[0].pp, ctx.getPet(kCaster).skills[0].pp,
             "the sibling did not cast 16925 again");
    parked.matches(ctx, "sibling attack leaves the mother parked");
    parked.matches(replay, "sibling attack leaves the replay parked");
    CHECK(landed_hit(replay).kind == kFixed && landed_hit(replay).amount == kLow,
          "the divergent attack did not alter the copied FIXED record");
    const Checkpoint sibling_parked(divergent);

    for (int i = 1; i < static_cast<int>(kFixedRolls.size()); ++i) {
        check_cast(*fork, i, [&](int side, Action action) {
            submit(*fork, side, action);
            submit(direct, side, action);
            Checkpoint(direct.context()).matches(replay, "683 replay vs independent FSM after each input");
            const auto& a = landed_hit(replay);
            const auto& b = landed_hit(direct.context());
            CHECK(a.valid == b.valid && a.actor == b.actor && a.kind == b.kind && a.amount == b.amount,
                  "the replay and independent FSM agree on the raw record");
            parked.matches(ctx, "replay inputs never advance the mother");
            sibling_parked.matches(divergent, "replay inputs never advance the sibling");
        });
    }
    CHECK(landed_hit(ctx).valid && landed_hit(ctx).kind == kFixed && landed_hit(ctx).amount == kLow &&
              landed_hit(divergent).kind == kNormal && landed_hit(divergent).amount == sibling_red,
          "replaying both later rolls leaves both parked raw records intact");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_random_fixed();
}
