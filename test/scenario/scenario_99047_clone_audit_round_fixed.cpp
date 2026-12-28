// Effect 60: unchanged DB move 24558, sole [60:2,150]. round_window.cpp
// installs both SKILL_EFFECT ticks. The first-moving cast can tick immediately;
// a later second mover ticks once at the mirrored timing, and Skip reaches neither.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 60;
constexpr int kMove = 24558;
constexpr int kFollow = 20010;
constexpr int kAgility = 20017;
constexpr int kBasic = 10037;
constexpr int kRounds = 2;
constexpr int kFixed = 150;
constexpr int kMaxHp = 1800;
constexpr unsigned kSeed = 1234u;
constexpr State kFirst = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr State kSecond = State::BATTLE_SECOND_SKILL_EFFECT;

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kFollow, kBasic, kBasic, kBasic},
                                           200, 80, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit target", {kAgility, kFollow, kBasic, kBasic, kBasic},
                                        120, 80, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

EffectFn check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 && skill.must_hit &&
              skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 5 && skill.carryEffects.empty(),
          "retain the unchanged sure-hit DB carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only core base priority is selected separately");
    const auto& e = check_native(skill, kEffect, {kRounds, kFixed});
    CHECK((skill.effectBranches().size() == 1 && e.left_round == 0 &&
           e.logic == EffectFactory::getInstance().getEffect(kEffect).logic &&
           skill.effectBranches().at(SkillExecResult::HIT).front().registerState == kFirst &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kRounds, kFixed} &&
           e.args.owned_vec_offsets.empty() && e.args.owned_vec_sizes.empty()),
          "60 is a single native action with the untagged original cast slice");
    return e.logic;
}

enum class Window { Live, Inactive, Removed };

void check_ticks(const BattleContext& ctx, int start, EffectFn cast, Window window) {
    for (const auto timing : {kFirst, kSecond}) {
        int live = 0;
        for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
            (void)key;
            if (node.getEffectId() != kEffect || !node.isRoundEffect() || node.isActionOneShot()) continue;
            CHECK(window != Window::Removed, "cleanup removed both expired 60 ticks");
            if (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
            ++live;
            CHECK(node.owner() == kOwner && node.source_id_ == kEffect && node.getTriggerState() == timing &&
                      node.scope_ == EffectScope::ON_STAGE && !node.once_ && node.getRegisteredRound() == start &&
                      node.getDurationRounds() == kRounds, "60 retained its original owner, window and timing");
            const auto& e = *node.getEffect();
            CHECK((e.logic == cast && EffectFactory::is_clone_audited(e) && !e.args.extra &&
                   e.args.owned_int_args == std::vector{kOwner, kFoe, kFixed} &&
                   e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
                  "60 ticks share the audited cast identity with a distinct three-integer owned slice");
        }
        // MUT(skills_effects): checked immediately after materialization, before a generic snapshot match.
        CHECK_EQ(live, window == Window::Live ? 1 : 0, "60 clone retained the live SKILL_EFFECT node in skills_effects");
    }
}

void check_display(const Checkpoint& cp) {
    const auto& buckets = cp.state.at("skillEffects");
    for (const auto timing : {kFirst, kSecond}) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
        CHECK(buckets.contains(key), "fullstate exposes both original 60 skill timings");
        const auto& entries = buckets.at(key).at("effects");
        CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& e) {
            return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("duration") == kRounds &&
                   e.at("isRoundEffect") == true && e.at("isExpired") == false && e.at("invalidated") == false;
        }), "fullstate marks the clone's 60 window as active");
    }
}

struct BeforeRound {
    int round;
    int owner_hp;
    int foe_hp;
    std::size_t from;
    explicit BeforeRound(const BattleContext& ctx)
        : round(ctx.roundCount), owner_hp(active(ctx, kOwner).hp()), foe_hp(active(ctx, kFoe).hp()),
          from(ctx.tape_.samples().size()) {}
};

void check_round(const BattleContext& ctx, const BeforeRound& before, int skill, int fixed, State timing) {
    fresh_decision(ctx);
    const int fixed_hits = count_events(ctx, before.from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE) return false;
        CHECK(e.actor == kOwner && e.target == kFoe && e.damage_kind == static_cast<int>(DamageKind::FIXED) &&
                  e.amount == fixed && e.state == static_cast<int>(timing),
              "the only damage is attributed 60 fixed pink at the correct skill timing");
        return true;
    });
    CHECK_EQ(fixed_hits, fixed > 0 ? 1 : 0, "the two timing entries do not double-hit or tick on skip/expiry");
    const int uses = count_events(ctx, before.from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_SKILL_USED || e.actor != kOwner) return false;
        CHECK_EQ(e.skill_id, skill, "the caster used the real expected DB skill");
        return true;
    });
    CHECK_EQ(uses, skill > 0 ? 1 : 0, "skipping is not a caster skill action");
    CHECK_EQ(ctx.roundCount, before.round + 1, "a full FSM round elapsed");
    CHECK_EQ(active(ctx, kOwner).hp(), before.owner_hp, "the fixture produces no incidental caster damage");
    CHECK_EQ(active(ctx, kFoe).hp(), before.foe_hp - fixed, "actual foe HP lost exactly the fixed amount");
}

EffectFn cast_window(Source& battle) {
    auto& ctx = battle.context();
    const auto cast = check_carrier(ctx.getPet(kOwner).skills[0]);
    check_native(ctx.getPet(kFoe).skills[0], 4, {4, 100, 2});
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const BeforeRound before(ctx);
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill); // The later foe's Agility takes effect on future move order.
    check_round(ctx, before, kMove, kFixed, kFirst);
    CHECK_EQ(ctx.ws.preemptive_right, PreemptiveRight::SEER_ROBOT_1, "the cast was first and ticked immediately");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the real carrier spent one PP");
    check_ticks(ctx, before.round, cast, Window::Live);
    return cast;
}

void test_round_fixed() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto cast = cast_window(mother);
    CHECK(cast_window(direct) == cast, "direct play independently cast the same function");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same live decision after the cast");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ticks(replay, start, cast, Window::Live);
    const Checkpoint cloned(replay);
    check_display(cloned);
    parked.matches(replay, "the clone retained both ticks and the original damage");

    // Probe an empty action while the window is still live, not after expiry.
    Source skip_direct(fixture(), kSeed);
    cast_window(skip_direct);
    auto sibling = mother.clone();
    const auto& skipped = sibling->context();
    parked.matches(skip_direct.context(), "separate direct skip control started at the same live decision");
    check_ticks(skipped, start, cast, Window::Live);
    const BeforeRound skip_before(skipped);
    submit(*sibling, kOwner, Action::Skip);
    submit(skip_direct, kOwner, Action::Skip);
    Checkpoint(skip_direct.context()).matches(skipped, "skip fork and its direct control match after the first input");
    submit(*sibling, kFoe, Action::SelectSkill, 1);
    submit(skip_direct, kFoe, Action::SelectSkill, 1);
    check_round(skipped, skip_before, -1, 0, kSecond);
    Checkpoint(skip_direct.context()).matches(skipped, "skip fork and its direct control match after the round");
    check_ticks(skipped, start, cast, Window::Inactive);
    parked.matches(root, "sibling skip did not advance or remove the source window");
    parked.matches(replay, "sibling skip did not change the matching fork");
    const Checkpoint sibling_parked(skipped);

    const auto both = [&](int side) {
        const Checkpoint before(direct.context());
        submit(*fork, side, Action::SelectSkill, 1);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(root, "fork input did not advance the parked source");
        sibling_parked.matches(skipped, "the skipped sibling stayed independent");
        submit(direct, side, Action::SelectSkill, 1);
        Checkpoint(direct.context()).matches(replay, "same-seed fork and direct FSM agree after each input");
    };
    for (int offset = 1; offset <= kRounds; ++offset) {
        const BeforeRound before(replay);
        CHECK_EQ(before.round, start + offset, "probe the last live round and its exact exclusive expiry");
        both(kOwner);
        both(kFoe);
        check_round(replay, before, kFollow, offset < kRounds ? kFixed : 0, kSecond);
        CHECK_EQ(replay.ws.preemptive_right, PreemptiveRight::SEER_ROBOT_2, "the faster target makes this a second-mover probe");
        check_ticks(replay, start, cast, offset < kRounds ? Window::Inactive : Window::Removed);
    }
    fresh_decision(direct.context());
    CHECK_EQ(active(replay, kOwner).skills[0].pp, 4, "no follow-up round recast the carrier");
    check_ticks(root, start, cast, Window::Live);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_round_fixed();
}
