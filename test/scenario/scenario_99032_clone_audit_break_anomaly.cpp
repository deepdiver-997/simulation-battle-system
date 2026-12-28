// Effect 889: SQLite attack 19669 has only [889:2], the modern Burn path.
// Scenario_072 B2 establishes the break gate; scenario_057 separates Modern
// from Ancient. Keep hit -> break -> anomaly -> red damage in tape order, then
// replay the resulting Burn's last live action and natural expiry.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 19669;
constexpr int kWindow = 20500;
constexpr int kWard = 22240;
constexpr int kAncientBurn = 24515;
constexpr int kBasic = 10037;
constexpr int kPower = 60;
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kDuration = 2;
constexpr int kHp = 1600;
constexpr int kTick = kHp / 8;
constexpr int kAccuracy = 100;
constexpr unsigned int kSeed = 1234u;

enum class Outcome { NoWindow, Burned, ModernImmune };

std::array<SeerRobot, 2> fixture(int carrier = kMove) {
    const auto owner = scenario::make_pet(1, "audit caster", {carrier, kBasic, kBasic, kBasic, kBasic}, 200, 110, kHp);
    const auto foe = scenario::make_pet(2, "audit opponent", {kWindow, kBasic, kWard, kBasic, kBasic}, 100, 90, kHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 80, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

bool live_window(const BattleContext& ctx) {
    const auto& nodes = ctx.skills_effects.at(State::BATTLE_ROUND_START, kFoe);
    return std::ranges::any_of(nodes, [&](const auto& entry) {
        const auto& node = entry.second;
        return node.getEffectId() == 58 && node.isRoundEffect() && !node.isActionOneShot() &&
               !node.isExpired(ctx.roundCount) && node.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

int burn_events(const BattleContext& ctx, std::size_t begin, EventType type, int actor, int target) {
    return count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == type && e.actor == actor && e.target == target && e.amount == kBurn;
    });
}

int burn_ticks(const BattleContext& ctx, std::size_t begin) {
    return count_events(ctx, begin, [](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.damage_kind != static_cast<int>(DamageKind::TRUE_DMG)) return false;
        CHECK(e.actor == kFoe && e.target == kFoe && e.amount == kTick &&
                  e.state == static_cast<int>(State::BATTLE_SECOND_ACTION_START),
              "Burn produces one self-attributed action-start true segment of one eighth max HP");
        return true;
    });
}

void prepare(Source& source, bool open_window) {
    auto& ctx = source.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    check_native(move, 889, {kBurn});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 85 &&
              move.accuracy == kAccuracy && !move.must_hit && move.effectBranches().size() == 1 &&
              move.carryEffects.empty(), "retain the full 19669 carrier including its real hit gate");
    check_native(ctx.getPet(kFoe).skills[0], 58, {2});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, open_window ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK(live_window(ctx) == open_window && ctx.has_round_effects(kFoe) == open_window &&
              !ctx.rule_center_.has_round_type(kFoe), "20500 alone supplies a genuine breakable 58 window");
}

bool modern_immune(const BattleContext& ctx) {
    return ctx.is_immune_effect(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT,
                                kBurn, static_cast<int>(ImmunityTier::Modern));
}

void open_modern_ward(Source& source) {
    auto& ctx = source.context();
    const auto& move = ctx.getPet(kFoe).skills[2];
    CHECK_EQ(move.id, kWard, "use the real paired immunity/reflect carrier");
    check_native(move, 191, {3});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill, 2);
    fresh_decision(ctx);
    CHECK(modern_immune(ctx) && ctx.rule_center_.has_reflect(kFoe), "22240 opened a modern-only immunity and a reflect window");
    CHECK(!ctx.is_immune_effect(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kBurn,
                                static_cast<int>(ImmunityTier::Ancient)),
          "the ward did not add an Ancient immunity");
}

int cast_break(Source& source, Outcome outcome) {
    auto& ctx = source.context();
    const bool success = outcome != Outcome::NoWindow;
    const bool burned = outcome == Outcome::Burned;
    const bool warded = outcome == Outcome::ModernImmune;
    CHECK(live_window(ctx) == success && modern_immune(ctx) == warded,
          "the break and anomaly gates start with their intended real prerequisites");
    const int round = ctx.roundCount;
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int hp = ctx.getPet(kFoe).hp();
    const auto begin = ctx.tape_.samples().size();
    auto rng = ctx.rng();
    CHECK(rng.next() % 100 < kAccuracy, "the natural accuracy ticket hits without changing 19669");
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real break cast completed a round");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the original attack spent one PP");
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch + (success ? 1 : 0), "only a successful break advances the foe epoch");
    CHECK(!live_window(ctx), "the 58 window is absent after the attempted break");

    enum Step { Use, Hit, Break, Burn, Immuned, Red, Tick };
    std::vector<Step> observed;
    int red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.actor == kFoe && e.target == kFoe && e.type == EventType::EVENT_TAKE_DAMAGE &&
                e.damage_kind == static_cast<int>(DamageKind::TRUE_DMG)) observed.push_back(Tick);
            CHECK(e.type != EventType::EVENT_CONTROLLED, "Burn is a weakening anomaly, not control");
            if (e.type == EventType::EVENT_ANOMALY_APPLIED || e.type == EventType::EVENT_ANOMALY_IMMUNED) {
                CHECK(e.actor == kOwner && e.target == kFoe && e.amount == kBurn,
                      "only the intended modern Burn attempt was emitted, with no reflected application");
                observed.push_back(e.type == EventType::EVENT_ANOMALY_APPLIED ? Burn : Immuned);
            }
            if (e.actor != kOwner || e.target != kFoe) continue;
            if (e.type == EventType::EVENT_SKILL_USED && e.skill_id == kMove) observed.push_back(Use);
            if (e.type == EventType::EVENT_HIT) observed.push_back(Hit);
            if (e.type == EventType::EVENT_BREAK) observed.push_back(Break);
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                observed.push_back(Red);
                red += e.amount;
            }
        }
    }
    std::vector<Step> expected{Use, Hit};
    if (success) expected.push_back(Break);
    if (burned) expected.push_back(Burn);
    if (warded) expected.push_back(Immuned);
    expected.push_back(Red);
    if (burned) expected.push_back(Tick);
    CHECK(observed == expected, "889 preserves use, hit, break, anomaly result, red and action-start tick order");
    CHECK_EQ(burn_ticks(ctx, begin), burned ? 1 : 0, "only successful Burn ticks in the target's cast-round action");
    CHECK(red > 0 && ctx.getPet(kFoe).hp() == hp - red - (burned ? kTick : 0),
          "separate the attack's red damage from 889's action-start true damage");
    CHECK_EQ(ctx.abnormal_status_end_round[kFoe][kBurn], burned ? round + kDuration : 0,
             "only a successful, unwarded break writes the future Burn end round");
    CHECK_EQ(ctx.abnormal_status_end_round[kOwner][kBurn], 0, "no Burn went to the caster");
    if (warded) {
        CHECK(modern_immune(ctx) && !ctx.rule_center_.has_reflect(kFoe),
              "the real break strips the reflect window, but not its separate modern immunity");
    }
    return round + kDuration;
}

void test_clone() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    prepare(mother, true);
    prepare(direct, true);
    const int end = cast_break(mother, Outcome::Burned);
    CHECK_EQ(cast_break(direct, Outcome::Burned), end, "independent same-seed FSM reached the same real Burn decision");
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "post-889 source and independent FSM agree");
    auto fork = mother.clone();
    auto& replay = fork->context();
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kBurn], end,
             "889 clone materialized the modern Burn timer in abnormal_status_end_round");
    CHECK(replay.has_active_abnormal_status(kFoe, kBurn), "Burn is still live at the cloned decision");
    parked.matches(replay, "889 clone retained the post-cast state and ordered events");
    const auto visible = nlohmann::json::parse(replay.getFullStateJson())
        .at("player1").at("party").at(replay.on_stage[kFoe]).at("abnormalStates");
    CHECK(visible.size() == 1 && visible.at(0).at("id") == kBurn &&
              visible.at(0).at("remaining") == end - replay.roundCount,
          "the cloned decision displays Burn and the exact remaining duration");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kFoe], 1, "the divergent branch switched out the burnt pet");
    CHECK_EQ(switched.abnormal_status_end_round[kFoe][kBurn], 0, "the switch clears only that branch's Burn");
    CHECK_EQ(switched.getPet(kFoe).hp(), kHp, "the healthy reserve does not inherit a Burn tick");
    parked.matches(ctx, "the sibling switch did not touch the parked source");
    parked.matches(replay, "the sibling switch did not touch the replay fork");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "branch input did not advance the independent battle");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "889 replay matches independent FSM after each input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "all raw anomaly slots agree after each input");
        parked.matches(ctx, "replay did not advance the source");
        sibling_parked.matches(switched, "replay did not advance the switched sibling");
    };
    for (bool active : {true, false}) {
        CHECK_EQ(replay.roundCount, active ? end - 1 : end, "replay crosses the precise Burn duration boundary");
        CHECK(replay.has_active_abnormal_status(kFoe, kBurn) == active, "Burn is active only before its end round");
        const auto begin = replay.tape_.samples().size();
        const int hp = replay.getPet(kFoe).hp();
        const int pp = replay.getPet(kFoe).skills[1].pp;
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        fresh_decision(direct.context());
        CHECK_EQ(burn_ticks(replay, begin), active ? 1 : 0, "the reconstituted Burn ticks before, not at, its end");
        CHECK_EQ(replay.getPet(kFoe).hp(), hp - (active ? kTick : 0), "only the live Burn damages the foe this round");
        CHECK_EQ(replay.getPet(kFoe).skills[1].pp, pp - 1, "Burn does not prevent the foe from attacking");
        CHECK_EQ(static_cast<int>(replay.ws.skill_power_view[kFoe]), active ? kPower / 2 : kPower,
                 "10037 uses half power only during Burn");
        CHECK_EQ(burn_events(replay, begin, EventType::EVENT_ANOMALY_EXPIRED, -1, kFoe), active ? 0 : 1,
                 "natural Burn expiry occurs once after the last live action");
        CHECK_EQ(replay.abnormal_status_end_round[kFoe][kBurn], active ? end : 0,
                 "the inactive timer is cleared by the end-round expiry step");
    }
    CHECK(ctx.has_active_abnormal_status(kFoe, kBurn), "the parked source still has its original Burn");
}

void test_controls() {
    Source empty(fixture(), kSeed);
    prepare(empty, false);
    cast_break(empty, Outcome::NoWindow);

    Source modern(fixture(), kSeed);
    prepare(modern, true);
    open_modern_ward(modern);
    cast_break(modern, Outcome::ModernImmune);

    // Ancient effect 12 is not admitted to these clone fixtures. Exercise its
    // real status carrier only in a separate direct battle, with no break.
    Source ancient(fixture(kAncientBurn), kSeed);
    open_modern_ward(ancient);
    auto& ctx = ancient.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    const auto hit = move.effectBranches().find(SkillExecResult::HIT);
    CHECK(move.id == kAncientBurn && move.must_hit && move.effectBranches().size() == 1 &&
              hit != move.effectBranches().end() && hit->second.size() == 1 && move.carryEffects.empty(),
          "24515 is the entire sure-hit Ancient control carrier");
    const auto& effect = hit->second.front().effect;
    CHECK((effect.id == 12 && effect.logic && effect.logic == EffectFactory::getInstance().getEffect(12).logic &&
              !Skills::is_parsed_unit_effect(effect) && effect.args.owned_int_args == std::vector{0, 1, 100}),
          "24515 uses the native Ancient Burn clause and unchanged 100 percent payload");
    const auto begin = ctx.tape_.samples().size();
    submit(ancient, kOwner, Action::SelectSkill);
    submit(ancient, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(modern_immune(ctx) && ctx.rule_center_.has_reflect(kFoe), "the Ancient carrier did not remove either modern ward component");
    CHECK(ctx.has_active_abnormal_status(kFoe, kBurn) && !ctx.has_active_abnormal_status(kOwner, kBurn),
          "Ancient Burn crossed the intact modern ward with no reflection");
    CHECK_EQ(burn_events(ctx, begin, EventType::EVENT_ANOMALY_APPLIED, kOwner, kFoe), 1,
             "the Ancient cast emitted exactly one successful target application");
    CHECK_EQ(burn_events(ctx, begin, EventType::EVENT_ANOMALY_IMMUNED, kOwner, kFoe), 0,
             "the Ancient cast did not trigger the modern ward's immunity event");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
    test_controls();
}
