// Effect 1239: DB move 27754 retains [1738:100,6; 1239:1,2]. The current
// 1738 parser admits the Fear unit, not the prose's other clauses: Fear
// lands even in a clean fixture. 1239 tests HP before healing, and its
// PERCENT_VALUE hit equals actual HP restored, not the nominal max-HP heal.
#include "clone_audit_harness.h"

#include <effects/effect_unit.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kHeal = 1239;
constexpr int kParsed = 1738;
constexpr int kMove = 27754;
constexpr int kBasic = 10037;
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);
constexpr int kFearRounds = 2;
constexpr int kHealDenom = 1;
constexpr int kLowDenom = 2;
constexpr int kOwnerMax = 1200;
constexpr int kFoeMax = 2500;
constexpr int kHalf = kOwnerMax / kLowDenom;
constexpr unsigned kSeed = 1234u;
constexpr State kTiming = State::BATTLE_FIRST_SKILL_EFFECT;

std::array<SeerRobot, 2> fixture(int initial_hp) {
    auto owner = scenario::make_pet(1, "audit caster", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 80, kOwnerMax);
    owner.hp() = initial_hp;
    const auto foe = scenario::make_pet(2, "audit target", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 80, kFoeMax);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 80, kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 &&
              skill.must_hit && skill.accuracy == 95 && skill.priority == 3 && skill.maxPP == 5 && skill.carryEffects.empty(),
          "use the unchanged DB carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is selected separately");
    const auto& raw = skill.rawEffectRecords();
    CHECK((raw.size() == 2 && raw[0].effect_id == kParsed && raw[0].args == std::vector{100, kFear} &&
           raw[1].effect_id == kHeal && raw[1].args == std::vector{kHealDenom, kLowDenom}),
          "retain both original DB fragments and their exact argument slices");
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit != branches.end() && hit->second.size() == 2,
          "retain the parsed 1738 and native 1239 HIT nodes");
    const auto& parsed = hit->second[0];
    const auto& heal = hit->second[1];
    CHECK(parsed.effect.id == kParsed && parsed.registerState == kTiming && parsed.effect.left_round == 0 &&
              Skills::is_parsed_unit_effect(parsed.effect), "1738 uses the admitted parsed program, not a stripped or native substitute");
    const auto& link = parsed.effect.args.parsed_unit;
    const auto* unit = link.program->unit_at(link.root_index);
    CHECK(unit && unit->primary_tag == PrimitiveTag::Anomaly && unit->target == 1 &&
              unit->param0 == kFear && unit->param1 == kFearRounds && unit->chance_value == 100 &&
              unit->condition == UnitCondition::None,
          "assert the current parser's actual Fear unit, not an unimplemented purge condition");
    const auto& e = heal.effect;
    CHECK(e.id == kHeal && heal.registerState == kTiming && e.left_round == 0 && e.logic &&
              e.logic == EffectFactory::getInstance().getEffect(kHeal).logic && EffectFactory::is_clone_audited(e) &&
              !e.args.extra && !Skills::is_parsed_unit_effect(e) && e.args.owned_int_args.size() == 4 &&
              e.args.owned_int_args[2] == kHealDenom && e.args.owned_int_args[3] == kLowDenom,
          "1239 uses the native audited handler with the original [1,2] payload");
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

int fear_events(const BattleContext& ctx, std::size_t from, EventType type, int actor) {
    return count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == type && e.actor == actor && e.target == kFoe && e.amount == kFear;
    });
}

struct BeforeCast {
    int round;
    int owner_hp;
    int foe_hp;
    int pp;
    std::size_t from;
    explicit BeforeCast(const BattleContext& ctx)
        : round(ctx.roundCount), owner_hp(active(ctx, kOwner).hp()), foe_hp(active(ctx, kFoe).hp()),
          pp(active(ctx, kOwner).skills[0].pp), from(ctx.tape_.samples().size()) {}
};

int check_cast(const BattleContext& ctx, const BeforeCast& before, bool expect_pink) {
    fresh_decision(ctx);
    const int restored = kOwnerMax - before.owner_hp;
    CHECK(restored > 0 && expect_pink == (before.owner_hp * kLowDenom < kOwnerMax),
          "probe the pre-heal HP threshold with nonzero actual restoration");
    CHECK_EQ(ctx.roundCount, before.round + 1, "the real carrier completed one round");
    CHECK_EQ(active(ctx, kOwner).skills[0].pp, before.pp - 1, "the untouched 27754 spent one PP");
    CHECK_EQ(active(ctx, kOwner).hp(), kOwnerMax, "1239 heals to full with its DB divisor of one");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], restored, "the workspace reports actual HP restored");
    CHECK_EQ(active(ctx, kFoe).hp(), before.foe_hp - (expect_pink ? restored : 0), "foe HP loss is exactly the gated actual heal");
    CHECK_EQ(count_events(ctx, before.from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_HEAL_RESTORED) return false;
        CHECK(e.target == kOwner && e.amount == restored && e.state == static_cast<int>(kTiming),
              "1239 emits one actual restoration at its SKILL_EFFECT timing");
        return true;
    }), 1, "only the native 1239 heals");
    CHECK_EQ(count_events(ctx, before.from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE) return false;
        CHECK(e.actor == kOwner && e.target == kFoe && e.amount == restored &&
                  e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE) && e.state == static_cast<int>(kTiming),
              "1239 deals equal-value percent-tier pink, not a fraction of foe HP or the nominal heal");
        return true;
    }), expect_pink ? 1 : 0, "at or above half HP there is no pink hit");
    CHECK_EQ(fear_events(ctx, before.from, EventType::EVENT_ANOMALY_APPLIED, kOwner), 1,
             "the original parsed clause still applies Fear independent of the heal/pink gate");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFear), before.round + kFearRounds,
             "Fear receives its actual parsed two-round timer");
    CHECK(ctx.has_active_abnormal_status(kFoe, kFear) && !ctx.has_active_abnormal_status(kOwner, kFear),
          "only the foe carries Fear");
    return restored;
}

int first_cast(Source& battle, int initial_hp, bool expect_pink) {
    auto& ctx = battle.context();
    check_carrier(ctx.getPet(kOwner).skills[0]);
    const BeforeCast before(ctx);
    CHECK_EQ(before.owner_hp, initial_hp, "fixture starts at the chosen boundary HP");
    CHECK(ctx.rule_center_.entries().empty() && !ctx.has_active_abnormal_status(kFoe, kFear),
          "the real 1738 parsed unit starts with no ward or pre-existing Fear");
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    return check_cast(ctx, before, expect_pink);
}

void test_heal_or_percent() {
    Source exactly_half(fixture(kHalf), kSeed);
    first_cast(exactly_half, kHalf, false);

    Source mother(fixture(kHalf - 1), kSeed);
    Source direct(fixture(kHalf - 1), kSeed);
    const int restored = first_cast(mother, kHalf - 1, true);
    CHECK_EQ(first_cast(direct, kHalf - 1, true), restored, "independent same-seed cast restored the same HP");
    const auto& root = mother.context();
    const int end = root.get_abnormal_status_end_round(kFoe, kFear);
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct FSM reached the same post-cast decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], restored,
             "1239 clone retained its nonzero actual-heal ledger in ws");
    check_carrier(active(replay, kOwner).skills[0]);
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kFear), end, "the parsed clause's Fear survives cloning");
    parked.matches(replay, "clone retained the full two-clause outcome");

    auto sibling = mother.clone();
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    submit(*sibling, kOwner, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kFoe], 1, "only the sibling switched targets");
    CHECK_EQ(swapped.get_abnormal_status_end_round(kFoe, kFear), 0, "only the switch branch cleared its Fear");
    CHECK_EQ(active(swapped, kFoe).hp(), kFoeMax, "reserve is unharmed by pink damage to the old target");
    CHECK_EQ(swapped.seerRobot[kFoe].elfPets[0].hp(), kFoeMax - restored, "the benched target kept the actual pink loss");
    parked.matches(root, "sibling did not alter the parked mother");
    parked.matches(replay, "sibling did not alter the replay fork");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork input never advances direct play");
        parked.matches(root, "fork input never advances the mother");
        CHECK_EQ(root.ws.last_heal_amount[kOwner], restored, "the source heal ledger remains parked");
        CHECK_EQ(root.get_abnormal_status_end_round(kFoe, kFear), end, "the source Fear timer remains parked");
        switched.matches(swapped, "fork input never advances the switched sibling");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "fork and same-seed direct FSM agree after every input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "the exact anomaly timers agree");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "the actual heal ledgers agree");
    };

    const int target_pp = active(replay, kFoe).skills[0].pp;
    const auto from = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, end, "one full replay round reached Fear's strict end boundary");
    CHECK_EQ(active(replay, kFoe).skills[0].pp, target_pp, "Fear stopped the chosen attack before PP consumption");
    CHECK_EQ(active(replay, kOwner).hp(), kOwnerMax, "no attack damage while the target was feared");
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], 0, "the new round reset the replay ledger without changing the source");

    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, end + 1, "the second replay completed after Fear expired");
    CHECK_EQ(active(replay, kFoe).skills[0].pp, target_pp - 1, "the expired target could use its real attack");
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kFear), 0, "natural expiration cleared the raw slot");
    CHECK_EQ(fear_events(replay, from, EventType::EVENT_ANOMALY_EXPIRED, -1), 1, "one natural Fear expiry was delivered");

    const BeforeCast follow(replay);
    CHECK(follow.owner_hp > kHalf && follow.owner_hp < kOwnerMax, "the recovered attack opened a deficit above half HP");
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    check_cast(replay, follow, false);
    fresh_decision(direct.context());
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_heal_or_percent();
}
