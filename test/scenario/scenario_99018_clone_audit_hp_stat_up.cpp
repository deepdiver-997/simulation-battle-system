// Effect 1014: SQLite move 25502, unmodified HIT chain [1014:1,2; 971:4,3,2; 843:2,2].
// stat_dispel.cpp tests HP strictly above half; in this first-moving cast the
// ordinary HIT nodes run before 971's newly registered same-round drain tick.
// Check the boundary on cast, then clone the exact-half result and replay past
// both companion windows against an independent, same-seed direct FSM.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kBoost = 1014;
constexpr int kDrain = 971;
constexpr int kPriority = 843;
constexpr int kMove = 25502;
constexpr int kAttack = 10037;
constexpr int kHeal = 20309;
constexpr int kOwnerMaxHp = 3600;
constexpr int kHalf = kOwnerMaxHp / 2;
constexpr int kFoeMaxHp = 1200;
constexpr int kDrainAmount = kFoeMaxHp / 3;
constexpr int kDrainRounds = 4;
constexpr int kPriorityRounds = 2;
constexpr int kPriorityBonus = 2;
constexpr unsigned int kSeed = 1234u;
constexpr State kSkill1 = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr State kSkill2 = State::BATTLE_SECOND_SKILL_EFFECT;
constexpr State kMoveRight = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot, 2> fixture(int initial_hp) {
    auto owner = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 80, kOwnerMaxHp);
    owner.hp() = initial_hp;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack}, 150, 80, kOwnerMaxHp);
    const auto foe = scenario::make_pet(3, "audit opponent", {kHeal, kAttack, kAttack, kAttack, kAttack}, 120, 80, kFoeMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.must_hit && skill.carryEffects.empty(), "use the full sure-hit DB carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == kMoveRight &&
              Skills::is_base_priority_effect(selection.front().effect), "only the engine base priority is selected");
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit != branches.end() && hit->second.size() == 3,
          "all three original clauses must remain in the HIT branch");
    const auto check = [&](int i, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[i];
        const auto& effect = node.effect;
        const auto& args = effect.args.owned_int_args;
        CHECK(effect.id == id && node.registerState == kSkill1 && effect.left_round == 0 &&
                  effect.logic && effect.logic == EffectFactory::getInstance().getEffect(id).logic &&
                  EffectFactory::is_clone_audited(effect) && !Skills::is_parsed_unit_effect(effect) &&
                  !effect.args.extra && args.size() == payload.size() + 2 &&
                  std::equal(payload.begin(), payload.end(), args.begin() + 2),
              "keep the one-shot native DB clause and exact payload for " << id);
    };
    check(0, kBoost, {1, 2});
    check(1, kDrain, {kDrainRounds, 3, 2});
    check(2, kPriority, {kPriorityRounds, kPriorityBonus});
}

void check_levels(const BattleContext& ctx, int owner_level) {
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat], owner_level, "caster's authoritative stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kOwner][stat], owner_level, "caster's stage view in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kFoe][stat], 0, "opponent's stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kFoe][stat], 0, "opponent's stage view in slot " << stat);
    }
}

void check_window(const BattleContext& ctx, State timing, int id, int start, int duration, bool expected) {
    int live = 0;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() != id || !node.isRoundEffect() || node.isActionOneShot() ||
            node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        ++live;
        CHECK(node.getTriggerState() == timing && node.owner() == kOwner && node.source_id_ == id &&
                  node.scope_ == EffectScope::ON_STAGE && !node.once_ &&
                  node.getRegisteredRound() == start && node.getDurationRounds() == duration,
              "the companion window retains its original timing and epoch: " << id);
    }
    CHECK_EQ(live, expected ? 1 : 0, "live companion window count for " << id);
}

void check_windows(const BattleContext& ctx, int cast_round, bool switched = false) {
    const bool drain_live = !switched && ctx.roundCount < cast_round + kDrainRounds;
    const bool priority_live = !switched && ctx.roundCount < cast_round + 1 + kPriorityRounds;
    check_window(ctx, kSkill1, kDrain, cast_round, kDrainRounds, drain_live);
    check_window(ctx, kSkill2, kDrain, cast_round, kDrainRounds, drain_live);
    check_window(ctx, kMoveRight, kPriority, cast_round + 1, kPriorityRounds, priority_live);
}

void check_round_events(const BattleContext& ctx, std::size_t begin, int boost, int drain, bool attacks) {
    std::array<int, BattleContext::kAbilityLevelSlotCount> stat_events{};
    int fixed = 0;
    int normal = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_STAT_CHANGED) {
                CHECK(boost > 0 && e.target == kOwner && e.stat_index >= 0 &&
                          e.stat_index < BattleContext::kAbilityLevelSlotCount &&
                          e.level_delta == boost && e.level_after == boost && fixed == 0,
                      "1014 changes only the caster's stages before the first-cast drain");
                ++stat_events[e.stat_index];
            }
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::FIXED)) {
                ++fixed;
                CHECK_EQ(e.amount, drain, "971 drained the expected fixed amount");
            } else if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                normal += e.amount;
            }
        }
    }
    for (int count : stat_events) CHECK_EQ(count, boost > 0 ? 1 : 0, "one 1014 change per slot only on cast");
    CHECK_EQ(fixed, drain > 0 ? 1 : 0, "971 ticks once per eligible round and not outside the window");
    CHECK(attacks ? normal > 0 : normal == 0, "only the follow-up attack deals normal damage");
}

void first_cast(Source& battle, int initial_hp, int boost, int drain) {
    auto& ctx = battle.context();
    check_carrier(ctx.getPet(kOwner).skills[0]);
    check_levels(ctx, 0);
    CHECK_EQ(ctx.getPet(kOwner).hp(), initial_hp, "the fixture starts on the specified side of half HP");
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int start = ctx.roundCount;
    const auto begin = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "the carrier moved first before the foe's heal");
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], 0, "843 does not add priority on the casting round");
    CHECK_EQ(ctx.roundCount, start + 1, "the original cast advanced the FSM by one round");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the original move spent one PP");
    check_levels(ctx, boost);
    check_round_events(ctx, begin, boost, drain, false);
    CHECK_EQ(ctx.getPet(kOwner).hp(), initial_hp + drain, "971 can bring the caster above half after 1014 is done");
    check_windows(ctx, start);
}

void test_hp_stat_up() {
    Source below(fixture(kHalf - 1), kSeed);
    first_cast(below, kHalf - 1, 1, 2 * kDrainAmount);
    Source above(fixture(kHalf + 1), kSeed);
    first_cast(above, kHalf + 1, 2, kDrainAmount);

    Source mother(fixture(kHalf), kSeed);
    Source direct(fixture(kHalf), kSeed);
    auto& ctx = mother.context();
    const int start = ctx.roundCount;
    // Exact half: 1014 gives +1, not +2; 971 also uses its base, not doubled, drain.
    first_cast(mother, kHalf, 1, kDrainAmount);
    first_cast(direct, kHalf, 1, kDrainAmount);
    const int parked_hp = ctx.getPet(kOwner).hp();
    const int parked_pp = ctx.getPet(kOwner).skills[0].pp;
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent same-seed FSM reached the same post-cast decision");

    auto fork = mother.clone();
    CHECK_EQ(fork->context().ability_levels[kOwner][kAbilityLevelIndexHit], 1,
             "1014 clone materialized the nonzero Accuracy stage");
    auto& replay = fork->context();
    check_levels(replay, 1);
    parked.matches(replay, "the fork retained the real carrier's post-cast decision");
    const Checkpoint cloned(replay);
    const auto visible_window = [&](State timing, int id) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
        const auto& entries = cloned.state.at("skillEffects").at(key).at("effects");
        return std::any_of(entries.begin(), entries.end(), [id](const auto& e) {
            return e.at("effectId") == id && e.at("sourceId") == id &&
                   e.at("isExpired") == false && e.at("invalidated") == false;
        });
    };
    CHECK(visible_window(kSkill1, kDrain) && visible_window(kMoveRight, kPriority),
          "fullstate exposes both live companion effects in the fork");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the sibling switched to the reserve");
    check_levels(switched, 0);
    check_windows(switched, start, true);
    const auto& benched = switched.seerRobot[kOwner].elfPets[0];
    CHECK_EQ(benched.hp(), parked_hp, "switching retained the old caster's HP");
    CHECK_EQ(benched.skills[0].pp, parked_pp, "switching retained the old caster's spent PP");
    CHECK_EQ(switched.seerRobot[kOwner].elfPets[1].hp(), kOwnerMaxHp, "the reserve kept its own HP");
    parked.matches(ctx, "the mother did not switch");
    parked.matches(replay, "the replay fork did not switch");
    check_levels(ctx, 1);
    check_levels(replay, 1);
    const Checkpoint switched_checkpoint(switched);

    const auto replay_input = [&](int side, int slot) {
        submit(*fork, side, Action::SelectSkill, slot);
        submit(direct, side, Action::SelectSkill, slot);
        Checkpoint(direct.context()).matches(replay, "fork and independent direct FSM agree after each input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "all raw anomaly slots agree after each input");
        parked.matches(ctx, "replay never advanced the parked mother");
        switched_checkpoint.matches(switched, "replay never advanced the switched sibling");
        check_levels(ctx, 1);
        check_levels(switched, 0);
    };
    const int attack_pp = replay.getPet(kOwner).skills[1].pp;
    for (int offset = 1; offset <= kDrainRounds; ++offset) {
        const auto begin = replay.tape_.samples().size();
        const int hp_before = replay.getPet(kOwner).hp();
        const int drain = offset < kDrainRounds ? kDrainAmount : 0;
        replay_input(kOwner, 1);
        replay_input(kFoe, 0);
        fresh_decision(replay);
        fresh_decision(direct.context());
        CHECK_EQ(replay.roundCount, start + offset + 1, "one completed round per replay pair");
        CHECK_EQ(replay.getPet(kOwner).skills[1].pp, attack_pp - offset, "real follow-up attack spent PP");
        CHECK_EQ(replay.getPet(kOwner).skills[0].pp, parked_pp, "the original carrier was not recast");
        check_levels(replay, 1);
        check_levels(direct.context(), 1);
        check_round_events(replay, begin, 0, drain, true);
        CHECK_EQ(replay.getPet(kOwner).hp(), hp_before + drain, "only the live 971 ticks heal after the cast");
        CHECK_EQ(replay.ws.preemptive_level[kOwner], offset <= kPriorityRounds ? kPriorityBonus : 0,
                 "843 grants priority for the next two rounds only");
        CHECK_EQ(replay.ws.preemptive_level[kOwner], direct.context().ws.preemptive_level[kOwner],
                 "the clone and direct FSM agree on effective priority");
        check_windows(replay, start);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_hp_stat_up();
}
