// Effect 15: DB move 23095 (sole [15:50], 60 accuracy). Check the two
// local draws, the live fear timer across a real decision fork, and natural
// expiry. For the Ancient/Modern split see scenario_057 and DB wards 48/191.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kMove = 23095;
constexpr int kBasic = 10001;
constexpr int kAncient = 22179;
constexpr int kModern = 22240;
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);
constexpr int kChance = 50;
constexpr int kAccuracy = 60;
constexpr int kDuration = 2;
constexpr unsigned kSuccessSeed = 1u;
constexpr unsigned kFailSeed = 2u;

std::array<SeerRobot, 2> fixture(int ward = kBasic, int move = kMove) {
    const auto pet = [](int id, int skill, int speed) {
        return scenario::make_pet(id, "audit fixture", {skill, kBasic, kBasic, kBasic, kBasic}, speed, 90, 1200);
    };
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({pet(1, move, 200), empty, empty, empty, empty, empty}),
            SeerRobot({pet(2, ward, 100), pet(3, kBasic, 90), empty, empty, empty, empty})};
}

void check_live_fear(const BattleContext& ctx, int end) {
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFear), end,
             "live Ancient fear timer must retain its exact end round");
    CHECK(ctx.has_active_abnormal_status(kFoe, kFear) && !ctx.has_active_abnormal_status(kCaster, kFear),
          "fear is live only on the original target");
    const auto full = nlohmann::json::parse(ctx.getFullStateJson());
    const auto& visible = full.at("player1").at("party").at(ctx.on_stage[kFoe]).at("abnormalStates");
    CHECK(visible.size() == 1 && visible.at(0).at("id") == kFear &&
              visible.at(0).at("remaining") == end - ctx.roundCount,
          "fullstate exposes fear with the remaining time of the authoritative slot");
}

void check_no_fear(const BattleContext& ctx) {
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kFear), 0, "the target has no fear timer");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kCaster, kFear), 0, "fear was not reflected");
}

int fear_events(const BattleContext& ctx, std::size_t begin, EventType type, int actor, int target) {
    return count_events(ctx, begin, [&](const BattleEvent& event) {
        return event.type == type && event.actor == actor && event.target == target && event.amount == kFear;
    });
}

int cast_fear(Source& source, bool expected_roll, bool ancient_ward = false) {
    auto& ctx = source.context();
    const auto& skill = ctx.getPet(kCaster).skills[0];
    check_native(skill, 15, {kChance});
    CHECK(skill.id == kMove && skill.accuracy == kAccuracy && !skill.must_hit,
          "use the original DB carrier, including its hit predicate");
    const int cast_round = ctx.roundCount;
    const int pp = skill.pp;
    const auto begin = ctx.tape_.samples().size();
    const auto compatibility_state = sbs_rand_state();
    auto expected_rng = ctx.rng();
    CHECK(expected_rng.next() % 100 < kAccuracy, "fixture seed must hit before the fear roll");
    CHECK((expected_rng.next() % 100 < kChance) == expected_roll, "fixture seed selects the intended fear outcome");
    submit(source, kCaster, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, cast_round + 1, "the cast completed one real round");
    CHECK_EQ(skill.pp, pp - 1, "the DB move actually executed and spent PP");
    CHECK(ctx.rng().state() == expected_rng.state() && ctx.rng().draw_count() == expected_rng.draw_count(),
          "the current context consumes exactly the hit and attachment draws, none for duration");
    CHECK_EQ(sbs_rand_state(), compatibility_state, "the compatibility RNG was not used");
    const bool applied = expected_roll && !ancient_ward;
    CHECK_EQ(fear_events(ctx, begin, EventType::EVENT_ANOMALY_APPLIED, kCaster, kFoe), applied ? 1 : 0,
             "the successful Ancient cast lands exactly one fear on its original target");
    CHECK_EQ(fear_events(ctx, begin, EventType::EVENT_ANOMALY_APPLIED, kFoe, kCaster), 0,
             "Ancient fear never bounces back from the ward");
    CHECK_EQ(fear_events(ctx, begin, EventType::EVENT_ANOMALY_IMMUNED, kCaster, kFoe), ancient_ward ? 1 : 0,
             "only the Ancient ward blocks the successful fear roll");
    const int end = cast_round + kDuration;
    if (applied) check_live_fear(ctx, end);
    else check_no_fear(ctx);
    return end;
}

void test_clone() {
    Source mother(fixture(), kSuccessSeed);
    Source direct(fixture(), kSuccessSeed);
    auto& ctx = mother.context();
    const int end = cast_fear(mother, true);
    CHECK_EQ(cast_fear(direct, true), end, "a second battle reached the same fear checkpoint without cloning");
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent direct battle at the clone decision");
    auto fork = mother.clone();
    check_live_fear(fork->context(), end);
    const auto& cloned_effect = check_native(fork->context().getPet(kCaster).skills[0], 15, {kChance});
    CHECK(cloned_effect.logic == check_native(ctx.getPet(kCaster).skills[0], 15, {kChance}).logic,
          "the branch retains the same audited registered function pointer");
    parked.matches(fork->context(), "cloned fear checkpoint");

    auto sibling = mother.clone();
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    submit(*sibling, kCaster, Action::Skip);
    fresh_decision(sibling->context());
    CHECK_EQ(sibling->context().on_stage[kFoe], 1, "the sibling chose the reserve");
    check_no_fear(sibling->context());
    parked.matches(ctx, "mother after sibling switched out the feared pet");
    parked.matches(fork->context(), "replay fork after sibling switched out the feared pet");
    parked.matches(direct.context(), "direct battle after sibling switched out the feared pet");

    const auto both = [&](int side, Action action, int index = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, index);
        before.matches(direct.context(), "advancing the fork cannot advance the direct battle");
        parked.matches(ctx, "the source stays parked while the fork advances");
        submit(direct, side, action, index);
        Checkpoint(direct.context()).matches(fork->context(), "same-seed direct replay through fear");
    };
    const auto begin = ctx.tape_.samples().size();
    auto& replay = fork->context();
    const auto& basic = replay.getPet(kFoe).skills[1];
    const int pp = basic.pp;
    const int hp = replay.getPet(kCaster).hp();
    const auto rng = replay.rng().state();
    both(kCaster, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, end, "fear stops being active at its exact end round");
    CHECK(!replay.has_active_abnormal_status(kFoe, kFear) && basic.pp == pp &&
              replay.getPet(kCaster).hp() == hp && replay.rng().state() == rng,
          "while feared the chosen attack did not execute, spend PP, or roll");
    both(kCaster, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, end + 1, "two complete post-clone rounds matched the direct battle");
    CHECK(basic.pp == pp - 1 && replay.getPet(kCaster).hp() < hp && replay.rng().state() != rng,
          "at expiry the target can attack, deal damage, and advance only its own battle RNG");
    check_no_fear(replay);
    CHECK_EQ(fear_events(replay, begin, EventType::EVENT_ANOMALY_EXPIRED, -1, kFoe), 1,
             "one natural expiry is emitted after the timer is cleared");
}

void test_wards() {
    for (int ward : {kAncient, kModern}) {
        Source source(fixture(ward), kSuccessSeed);
        auto& ctx = source.context();
        const bool ancient = ward == kAncient;
        const int effect = ancient ? 48 : 191;
        const auto tier = ancient ? ImmunityTier::Ancient : ImmunityTier::Modern;
        const auto& skill = ctx.getPet(kFoe).skills[0];
        check_native(skill, effect, {3});
        const int pp = skill.pp;
        submit(source, kCaster, Action::Skip);
        submit(source, kFoe, Action::SelectSkill);
        fresh_decision(ctx);
        CHECK_EQ(skill.pp, pp - 1, "the real ward move spent PP");
        CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [&](const RuleTicket& t) {
            return t.target == kFoe && t.source_effect_id == effect && t.category == RuleCategory::IMMUNE &&
                   t.tier == static_cast<int>(tier) && !ctx.rule_center_.is_expired(t, ctx.roundCount);
        }), "the target has the requested live immunity tier before the fear cast");
        CHECK(ctx.rule_center_.has_reflect(kFoe) == !ancient, "only the modern ward can reflect");
        cast_fear(source, true, ancient);
    }
}

void test_mixed_move_is_rejected() {
    // DB move 11219 also carries unverified 6. Auditing 15 cannot admit that whole move.
    Source source(fixture(kBasic, 11219), kSuccessSeed);
    auto& ctx = source.context();
    bool audited_fear = false, unverified_other = false;
    for (const auto& [result, nodes] : ctx.getPet(kCaster).skills[0].effectBranches()) {
        for (const auto& node : nodes) {
            const auto& effect = node.effect;
            audited_fear |= effect.id == 15 && EffectFactory::is_clone_audited(effect);
            unverified_other |= effect.id == 6 && !EffectFactory::is_clone_audited(effect) &&
                                !Skills::is_parsed_unit_effect(effect);
        }
    }
    CHECK(audited_fear && unverified_other, "the mixed DB move really contains both clauses");
    std::string error;
    std::lock_guard lock(ctx.run_mutex);
    CHECK(!BattleClone::owned_at_decision(ctx, error) && error.find("skill 11219 has an unverified branch effect") != std::string::npos,
          "an audited 15 does not bypass admission of the other clause: " << error);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
    Source failed(fixture(), kFailSeed);
    cast_fear(failed, false);
    test_wards();
    test_mixed_move_is_rejected();
}
