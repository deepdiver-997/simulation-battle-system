// Effect 609: full SQLite 16688 [609:7] doubles the power view (not the
// final damage) only while its actual target has Modern Fatigue. The real
// 36236 [22:100,3] sets the timer. Clone after a real boosted hit, while the
// completed round's 300 power view and one active round of Fatigue remain.
// No moves, hit rules, or effects are replaced.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kStrike = 16688, kApply = 36236, kBoost = 20010, kBasic = 10037;
constexpr int kPower = 150, kAtk = 0;
constexpr int kFatigue = static_cast<int>(AbnormalStatusId::Fatigue);
static_assert(kFatigue == 7);

std::array<SeerRobot, 2> fixture() {
    // Neutral, no traits/soul marks. These four DB moves all have zero base crit.
    const auto owner = scenario::make_pet(1, "audit attacker", {kStrike, kApply, kBoost, kBasic, kBasic},
                                          200, 100, 4000);
    const auto foe = scenario::make_pet(2, "audit target", {kBasic, kBasic, kBasic, kBasic, kBasic},
                                        100, 100, 4000);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic},
                                            100, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

struct AuditCheckpoint {
    Checkpoint base; // Full HP/PP/stage state, canonical buckets, RNG state and tape.
    decltype(BattleContext::abnormal_status_end_round) raw_timers;
    decltype(std::declval<const BattleContext&>().rng().draw_count()) draws;

    explicit AuditCheckpoint(const BattleContext& ctx)
        : base(ctx), raw_timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {}

    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == raw_timers, label << ": raw timer slots differ");
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
    }
};

int prepare(Source& fight) {
    const auto& ctx = fight.context();
    const auto& attacker = pet(ctx, kOwner);
    const auto& strike = attacker.skills[0];
    const auto& fatigue = attacker.skills[1];
    const auto& boost = attacker.skills[2];
    check_native(strike, 609, {7});
    check_native(fatigue, 22, {100, 3});
    check_native(boost, 4, {0, 100, 2});
    CHECK(strike.id == kStrike && strike.type == SkillType::Physical && strike.power == kPower &&
          strike.accuracy == 95 && !strike.must_hit && strike.priority == 0 && strike.pp == 5,
          "use the complete original 16688 without forcing its genuine 95% hit roll");
    CHECK(fatigue.id == kApply && fatigue.type == SkillType::Special && fatigue.power == 150 &&
          fatigue.accuracy == 95 && fatigue.must_hit && fatigue.priority == 0 && fatigue.pp == 5,
          "use the complete original 36236 with its original hit rules and finite PP");

    const int boost_pp = boost.pp;
    submit(fight, kOwner, Action::SelectSkill, 2);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(boost.pp == boost_pp - 1 && ctx.ability_level(kOwner, kAtk) == 2,
          "the real Sword Dance establishes a nondefault attack stage before cloning");

    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx, kFoe).hp();
    const int end = ctx.roundCount + 3;
    submit(fight, kOwner, Action::SelectSkill, 1);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(fatigue.pp == 4 && pet(ctx, kFoe).hp() < hp, "the actual 36236 dealt red damage and paid PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kFatigue;
    }), 1, "exactly one real Modern Fatigue application by 36236");
    CHECK(ctx.has_active_abnormal_status(kFoe, kFatigue) && !ctx.has_active_abnormal_status(kOwner, kFatigue) &&
          ctx.get_abnormal_status_end_round(kFoe, kFatigue) == end && ctx.roundCount == end - 2,
          "reach a fresh decision with two rounds left before the initial 609 hit");
    return end;
}

int strike(auto& fight, bool fatigued, bool switch_foe = false) {
    const auto& ctx = fight.context();
    const int target_slot = switch_foe ? 1 : 0;
    const auto& target = ctx.seerRobot[kFoe].elfPets[target_slot];
    const int hp = target.hp(), target_pp = target.skills[0].pp;
    const auto& move = pet(ctx, kOwner).skills[0];
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, Action::SelectSkill, 0);
    submit(fight, kFoe, switch_foe ? Action::ChoosePet : fatigued ? Action::SelectSkill : Action::Skip,
           switch_foe ? 1 : 0);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == target_slot && move.pp == pp - 1 && move.power == kPower,
          "the original 16688 was used against the intended target, without editing panel power");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kStrike;
    }), 1, "the genuine carrier was executed exactly once");
    const auto& view = ctx.ws.skill_power_view[kOwner];
    const int expected = fatigued ? 300 : 150;
    CHECK_EQ(view.value, expected, "609_POWER_FROM_TARGET_FATIGUE: real 16688 uses 300 only against active target Fatigue");
    const int red = ctx.ws.raw_attack_damage[kOwner];
    // The genuine +2 stage makes 100 Atk into 200 against 100 Def. The neutral
    // fixture gives 1x effectiveness and no STAB. The two power bands are disjoint.
    const double unvaried = 0.84 * 2 * expected + 2;
    CHECK(red >= static_cast<int>(unvaried * 217 / 255) && red <= static_cast<int>(unvaried),
          "the standard red-damage recomputation uses the asserted power, not a final damage multiplier: " << red);
    CHECK_EQ(hp - target.hp(), red, "the new power changed actual red HP loss; Fatigue does not tick for damage");
    CHECK_EQ(target.skills[0].pp, target_pp, "a Fatigued foe cannot spend PP; the switch/skip controls also spend none");
    return red;
}

void test_609() {
    const auto robots = fixture();
    Source mother(robots, 1234u), direct(robots, 1234u);
    const int end = prepare(mother);
    CHECK_EQ(prepare(direct), end, "the independent same-seed FSM made the same Fatigue window");
    const auto& root = mother.context();
    AuditCheckpoint(root).matches(direct.context(), "same-seed prefix before the first real 609 hit");
    const int prefix_red = strike(mother, true);
    const int direct_prefix_red = strike(direct, true);
    CHECK_EQ(direct_prefix_red, prefix_red, "both live FSMs dealt the same real red damage with power 300 before cloning");
    CHECK(root.roundCount == end - 1 && root.ws.skill_power_view[kOwner].value == 300 &&
          root.ws.raw_attack_damage[kOwner] == prefix_red && prefix_red > 0 &&
          root.has_active_abnormal_status(kFoe, kFatigue) && root.get_abnormal_status_end_round(kFoe, kFatigue) == end,
          "park after real 609 with 300 power, real red damage, and one round left on the target timer");
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "same-seed prefix after real 609 dealt red damage");
    std::cout << "[609] pre-clone mother/direct: power=" << root.ws.skill_power_view[kOwner].value
              << " red=" << prefix_red << '/' << direct_prefix_red << std::endl;
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    for (const auto* branch : {&replay, &other}) {
        CHECK(branch->ws.skill_power_view[kOwner].value == 300 && branch->ws.raw_attack_damage[kOwner] == prefix_red &&
              branch->has_active_abnormal_status(kFoe, kFatigue) &&
              branch->get_abnormal_status_end_round(kFoe, kFatigue) == end,
              "the admitted branch has the copied nondefault 609 power view, real red damage and active Fatigue timer");
        parked.matches(*branch, "admitted branch copied the full decision after 609 actually fired");
    }
    std::cout << "[609] clone admission: round=" << replay.roundCount << " target Fatigue end=" << end
              << " copied power=" << replay.ws.skill_power_view[kOwner].value << " copied red=" << replay.ws.raw_attack_damage[kOwner]
              << " attack stage=" << replay.ability_level(kOwner, kAtk) << std::endl;

    const int original_hp = pet(other, kFoe).hp();
    const int healthy_red = strike(*sibling, false, true);
    CHECK(!other.has_active_abnormal_status(kFoe, kFatigue) && other.get_abnormal_status_end_round(kFoe, kFatigue) == 0 &&
          other.seerRobot[kFoe].elfPets[0].hp() == original_hp,
          "a real switch clears the active condition and the strike lands on the unfatigued reserve");
    parked.matches(root, "switching branch did not change the original");
    parked.matches(replay, "switching branch did not change the replay");
    parked.matches(direct.context(), "switching branch did not change independent straight play");
    const AuditCheckpoint switched(other);
    std::cout << "[609] switched target: power=150 red=" << healthy_red << std::endl;

    for (int round = root.roundCount; round <= end; ++round) {
        const bool active = round < end;
        CHECK_EQ(replay.roundCount, round, "the fork reached the expected round boundary");
        CHECK_EQ(replay.has_active_abnormal_status(kFoe, kFatigue), active,
                 "the real target's timer has an exclusive end");
        const AuditCheckpoint before(replay);
        const int straight_red = strike(direct, active);
        before.matches(replay, "straight play cannot advance the fork");
        const int replay_red = strike(*fork, active);
        CHECK_EQ(replay_red, straight_red, "the cloned and independently played attack give identical red damage");
        AuditCheckpoint(direct.context()).matches(replay, "same-seed continuation with real hits and natural expiry");
        parked.matches(root, "progressing the replay did not change the mother");
        switched.matches(other, "progressing the replay did not change its sibling");
        std::cout << "[609] round=" << round << " active=" << active << " power="
                  << replay.ws.skill_power_view[kOwner].value << " red=" << straight_red << std::endl;
    }
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kFatigue), 0, "normal expiry clears the raw target timer");
    CHECK_EQ(count_events(replay, 0, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_EXPIRED && e.target == kFoe && e.amount == kFatigue;
    }), 1, "exactly one natural Fatigue expiry in the real continuation");
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_609();
}
