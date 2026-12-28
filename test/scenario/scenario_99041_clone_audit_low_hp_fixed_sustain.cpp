// Effect 717: unchanged DB move 25003 [585:1,1,1,1,1,1; 717:4,3,2; 843:2,1].
// Audit existing mortarion_skills.cpp behavior, not the template's wording:
// below half HP, 717 doubles both nominal fixed damage and the heal request,
// as separate calls. Actual gain can be smaller (even zero) without shrinking
// the fixed hit. Its ROUND_START tick precedes 843 at MOVE_RIGHT and all skills.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kBoost = 585;
constexpr int kSustain = 717;
constexpr int kPriority = 843;
constexpr int kMove = 25003;
constexpr int kBasic = 10037;
constexpr int kFollow = 20010;
constexpr int kHeal = 20309;
constexpr int kMax = 1200;
constexpr int kWindow = 4;
constexpr int kDenom = 3;
constexpr int kLowDenom = 2;
constexpr int kHalf = kMax / kLowDenom;
constexpr int kFixed = kMax / kDenom;
constexpr int kPriorityWindow = 2;
constexpr int kBonus = 1;
constexpr unsigned kSeed = 1234u;
constexpr State kCastTiming = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr State kTickTiming = State::BATTLE_ROUND_START;
constexpr State kPriorityTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot, 2> fixture(int initial_hp) {
    auto caster = scenario::make_pet(1, "audit caster", {kMove, kFollow, kBasic, kBasic, kBasic}, 200, 80, kMax);
    caster.hp() = initial_hp;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 150, 80, kMax);
    const auto foe = scenario::make_pet(3, "audit foe", {kHeal, kBasic, kBasic, kBasic, kBasic}, 100, 80, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

struct Logic { EffectFn sustain; EffectFn priority; };

Logic check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 && skill.must_hit &&
              skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 5 && skill.carryEffects.empty(),
          "use the unchanged sure-hit DB carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == kPriorityTiming &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is a selection node");
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit != branches.end() && hit->second.size() == 3,
          "retain all three original HIT nodes");
    const auto clause = [&](int index, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[index];
        const auto& e = node.effect;
        const auto& args = e.args.owned_int_args;
        CHECK(e.id == id && node.registerState == kCastTiming && e.left_round == 0 &&
                  e.logic && e.logic == EffectFactory::getInstance().getEffect(id).logic &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  args.size() == payload.size() + 2 && std::equal(payload.begin(), payload.end(), args.begin() + 2),
              "native DB clause has its unmodified slice and timing: " << id);
        return e.logic;
    };
    clause(0, kBoost, {1, 1, 1, 1, 1, 1});
    return {clause(1, kSustain, {kWindow, kDenom, kLowDenom}), clause(2, kPriority, {kPriorityWindow, kBonus})};
}

const ContinuousEffect* live_tick(const BattleContext& ctx, State timing, int id) {
    const ContinuousEffect* live = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() != id || !node.isRoundEffect() || node.isActionOneShot() ||
            node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!live, "only one live round node per timing and effect ID");
        live = &node;
    }
    return live;
}

void check_node(const ContinuousEffect& node, State timing, int id, int start, int rounds) {
    CHECK(node.owner() == kOwner && node.getTriggerState() == timing && node.source_id_ == id &&
              node.scope_ == EffectScope::ON_STAGE && !node.once_ && node.getRegisteredRound() == start &&
              node.getDurationRounds() == rounds, "the original stage window was retained for " << id);
}

void check_windows(const BattleContext& ctx, int start, Logic logic) {
    const auto* sustain = live_tick(ctx, kTickTiming, kSustain);
    // MUT(skills_effects): this dedicated check runs before any generic clone checkpoint.
    CHECK(sustain, "717 clone retained the live ROUND_START node in skills_effects");
    check_node(*sustain, kTickTiming, kSustain, start, kWindow);
    const auto& tick = *sustain->getEffect();
    CHECK((tick.logic == logic.sustain && EffectFactory::is_clone_audited(tick) && !tick.args.extra &&
           tick.args.owned_int_args == std::vector{kOwner, kFoe, kDenom, kLowDenom}),
          "the audited 717 tick retains its original four owned integers");
    const auto* priority = live_tick(ctx, kPriorityTiming, kPriority);
    CHECK(priority, "the genuine 843 companion has its separate MOVE_RIGHT node");
    check_node(*priority, kPriorityTiming, kPriority, start + 1, kPriorityWindow);
    const auto& boost = *priority->getEffect();
    CHECK((boost.logic == logic.priority && boost.args.owned_int_args == std::vector{kOwner, kFoe, kBonus}),
          "843 owns its separate next-round priority payload");
}

void check_stages(const BattleContext& ctx, int stage) {
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i], stage, "585 changes the caster's six stages only");
        CHECK_EQ(ctx.ws.view_levels[kOwner][i], stage, "585's live stage view matches the authority");
        CHECK_EQ(ctx.ability_levels[kFoe][i], 0, "the target did not get the 585 boosts");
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

void check_round(const BattleContext& ctx, const BeforeRound& before, int fixed, int owner_gain, int foe_gain) {
    fresh_decision(ctx);
    int fixed_hits = 0, owner_heals = 0, foe_heals = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE) {
                CHECK(e.actor == -1 && e.target == kFoe && e.damage_kind == static_cast<int>(DamageKind::FIXED) &&
                          e.amount == fixed && e.state == static_cast<int>(kTickTiming),
                      "717 uses the nominal fixed pink amount through fixed_damage at ROUND_START");
                ++fixed_hits;
            } else if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) {
                CHECK(e.amount == owner_gain && e.state == static_cast<int>(kTickTiming) && fixed_hits == 1,
                      "717 separately restores actual caster HP after the fixed hit at ROUND_START");
                ++owner_heals;
            } else if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kFoe) {
                CHECK(e.amount == foe_gain && e.state == static_cast<int>(State::BATTLE_SECOND_SKILL_EFFECT),
                      "the foe's genuine 43 heals later than the 717 tick");
                ++foe_heals;
            }
        }
    }
    CHECK_EQ(ctx.roundCount, before.round + 1, "a full FSM round elapsed");
    CHECK_EQ(fixed_hits, fixed > 0 ? 1 : 0, "only an eligible live tick deals fixed pink");
    CHECK_EQ(owner_heals, owner_gain > 0 ? 1 : 0, "no caster heal event at zero actual gain");
    CHECK_EQ(foe_heals, foe_gain > 0 ? 1 : 0, "the foe's later heal is tracked separately");
    CHECK_EQ(active(ctx, kOwner).hp(), before.owner_hp + owner_gain, "caster HP is based on actual gain");
    CHECK_EQ(active(ctx, kFoe).hp(), before.foe_hp - fixed + foe_gain, "foe HP reflects the separate fixed hit and its own heal");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], owner_gain, "the caster heal ledger records the actual gain");
}

Logic cast_window(Source& source, int initial_hp) {
    auto& ctx = source.context();
    const auto logic = check_carrier(ctx.getPet(kOwner).skills[0]);
    check_native(ctx.getPet(kFoe).skills[0], 43, {3});
    const BeforeRound before(ctx);
    CHECK_EQ(before.owner_hp, initial_hp, "start on the intended side of half HP");
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_round(ctx, before, 0, 0, 0);
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, 4, "the real carrier spent PP");
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], 0, "843 did not change the casting round's priority");
    check_stages(ctx, 1);
    check_windows(ctx, before.round, logic);
    return logic;
}

void test_sustain() {
    Source half(fixture(kHalf), kSeed);
    cast_window(half, kHalf);
    const BeforeRound equality(half.context());
    submit(half, kOwner, Action::SelectSkill, 1);
    submit(half, kFoe, Action::SelectSkill);
    check_round(half.context(), equality, kFixed, kFixed, kFixed); // Equal to half: no double.

    Source mother(fixture(kHalf - 1), kSeed);
    Source direct(fixture(kHalf - 1), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto logic = cast_window(mother, kHalf - 1);
    cast_window(direct, kHalf - 1);
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent same-seed FSM reached the same post-cast decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_windows(replay, start, logic);
    check_stages(replay, 1);
    const Checkpoint cloned(replay);
    const auto key = std::to_string(static_cast<int>(kTickTiming)) + "_p0";
    const auto& entries = cloned.state.at("skillEffects").at(key).at("effects");
    CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& e) {
        return e.at("effectId") == kSustain && e.at("sourceId") == kSustain &&
               e.at("isExpired") == false && e.at("invalidated") == false;
    }), "fullstate exposes the 717 window on the clone");
    parked.matches(replay, "clone retained the full carrier state");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kOwner], 1, "only the sibling switched the source pet");
    CHECK(!live_tick(swapped, kTickTiming, kSustain) && !live_tick(swapped, kPriorityTiming, kPriority),
          "the switch invalidated the sibling's stage windows");
    check_stages(swapped, 0);
    CHECK_EQ(swapped.seerRobot[kOwner].elfPets[0].hp(), kHalf - 1, "the benched caster retained its own HP");
    parked.matches(root, "sibling switch did not affect the source");
    parked.matches(replay, "sibling switch did not affect the replay fork");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(root, "replay left the mother parked before the first tick");
        switched.matches(swapped, "replay did not advance the switched sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed direct FSM agrees after each input");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "actual heal ledgers agree");
    };
    const auto step = [&](int offset, Action action, int fixed, int owner_gain, int foe_gain) {
        const BeforeRound before(replay);
        CHECK_EQ(before.round, start + offset, "replay probes the original window boundaries");
        both(kOwner, action, action == Action::SelectSkill ? 1 : 0);
        both(kFoe, Action::SelectSkill);
        check_round(replay, before, fixed, owner_gain, foe_gain);
        CHECK_EQ(replay.ws.preemptive_level[kOwner], offset <= kPriorityWindow ? kBonus : 0,
                 "843 applies only in its own shorter next-two-round window");
    };
    step(1, Action::SelectSkill, 2 * kFixed, kMax - (kHalf - 1), kFixed); // Fixed 800, actual gain 601.
    step(2, Action::Skip, 0, 0, kFixed); // Tick window is live, but skipping has no fixed hit.
    CHECK(live_tick(replay, kTickTiming, kSustain) && !live_tick(replay, kPriorityTiming, kPriority),
          "717 remains live after the shorter 843 window ends");
    step(3, Action::SelectSkill, kFixed, 0, kFixed); // Full HP does not cancel 717's fixed hit.
    CHECK(!live_tick(replay, kTickTiming, kSustain), "717 expires at the original cast round plus four");
    step(4, Action::SelectSkill, 0, 0, 0);
    CHECK_EQ(active(replay, kOwner).skills[0].pp, 4, "no follow-up round recast the carrier");
    fresh_decision(direct.context());
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_sustain();
}
