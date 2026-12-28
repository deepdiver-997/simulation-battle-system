// Effect 1138: full DB carrier 32129 [50,6,100,2], against the genuine
// 28469 [843:4,2] round-priority window. A break attempts 50% Fear; a failed
// Fear roll does not fall through. Only failure to break selects 100% Burn.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kCarrier = 32129, kWindow = 28469, kBasic = 10037;
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kHp = 3200, kBurnTick = kHp / 8, kDuration = 2;
enum class Outcome { Fear, FailedFearRoll, Burn };

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kCarrier, kBasic, kBasic, kBasic, kBasic}, 200, 110, kHp);
    const auto foe = scenario::make_pet(2, "audit opponent", {kWindow, kBasic, kBasic, kBasic, kBasic}, 100, 90, kHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kWindow, kBasic, kBasic, kBasic, kBasic}, 90, 80, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

bool live_843(const BattleContext& ctx) {
    const auto& nodes = ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kFoe);
    return std::ranges::any_of(nodes, [&](const auto& item) {
        const auto& node = item.second;
        return node.getEffectId() == 843 && node.isRoundEffect() && node.getRegisteredRound() <= ctx.roundCount &&
               !node.isExpired(ctx.roundCount) && node.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

void prepare(Source& source, bool window) {
    auto& ctx = source.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    check_native(move, 1138, {50, kFear, 100, kBurn});
    CHECK(move.id == kCarrier && move.type == SkillType::Physical && move.power == 85 &&
              move.accuracy == 95 && !move.must_hit && move.priority == 3 && move.pp == 20 &&
              move.effectBranches().size() == 1 && move.carryEffects.empty(),
          "32129 must retain its full DB payload, ordinary damage, accuracy and priority");
    const auto& buff = ctx.getPet(kFoe).skills[0];
    check_native(buff, 843, {4, 2});
    CHECK(buff.id == kWindow && buff.type == SkillType::Attribute && buff.accuracy == 95 && !buff.must_hit,
          "28469 is the genuine DB priority carrier, not a synthetic round ticket");
    const int pp = buff.pp;
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, window ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(buff.pp, pp - (window ? 1 : 0), "only the selected 28469 spends PP");
    CHECK(live_843(ctx) == window && ctx.has_round_effects(kFoe) == window &&
              !ctx.rule_center_.has_round_type(kFoe), "28469 alone opened the real breakable 843 window");
}

struct AnomalySamples final : ChanceResolver {
    std::vector<ChancePick> draws;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "passive observation must never choose an RNG outcome");
        return 0;
    }
    void record_sample(const ChancePoint& point, int outcome) override {
        if (point.kind == ChanceSiteKind::Engine && point.rule_id == static_cast<int>(EngineChanceRule::AnomalyApplication)) {
            draws.push_back({point, outcome});
        }
    }
};

int events(const BattleContext& ctx, std::size_t begin, EventType type, int actor, int target, int amount) {
    return count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == type && e.actor == actor && e.target == target && e.amount == amount;
    });
}

int burn_ticks(const BattleContext& ctx, std::size_t begin) {
    return count_events(ctx, begin, [](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.damage_kind != static_cast<int>(DamageKind::TRUE_DMG)) return false;
        CHECK(e.actor == kFoe && e.target == kFoe && e.amount == kBurnTick,
              "Burn deals one eighth max HP as self-attributed true damage");
        return true;
    });
}

int cast_1138(Source& source, Outcome expected) {
    auto& ctx = source.context();
    const bool breaks = expected != Outcome::Burn;
    const bool fear = expected == Outcome::Fear;
    CHECK(live_843(ctx) == breaks, "the expected branch is driven by a live 843 window or its absence");
    const int round = ctx.roundCount;
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int foe_pp = ctx.getPet(kFoe).skills[1].pp;
    const int hp = ctx.getPet(kFoe).hp();
    const auto begin = ctx.tape_.samples().size();
    AnomalySamples samples;
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill, 1);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the full 32129 attack completed a round");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the original carrier paid PP");
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch + (breaks ? 1 : 0), "only real removal advances the foe epoch");
    CHECK(!live_843(ctx) && !ctx.has_round_effects(kFoe), "the 843 window is not usable after the cast");
    CHECK_EQ(samples.draws.size(), breaks ? 1u : 0u,
             "a real break takes one natural Fear roll; the guaranteed Burn branch takes no application roll");
    if (breaks) {
        const auto& [point, outcome] = samples.draws.front();
        CHECK(point.subsite_id == kFear && point.actor == kOwner && point.target == kFoe && point.round == round &&
                  point.options == (std::vector<ChanceOption>{{1, 50}, {0, 50}}) && point.draw == ChanceDraw::LegacyModulo,
              "1138 declares exactly the real 50% Fear roll");
        CHECK_EQ(outcome, fear ? 1 : 0, "the chosen fixed seed naturally reaches the requested Fear outcome");
    }

    int red = 0;
    std::vector<EventType> observed;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.actor != kOwner || e.target != kFoe) continue;
            if ((e.type == EventType::EVENT_SKILL_USED && e.skill_id == kCarrier) || e.type == EventType::EVENT_HIT ||
                e.type == EventType::EVENT_BREAK || e.type == EventType::EVENT_ANOMALY_ATTACH_LOW_CHANCE ||
                e.type == EventType::EVENT_ANOMALY_APPLIED || e.type == EventType::EVENT_CONTROLLED) {
                observed.push_back(e.type);
            }
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                red += e.amount;
                observed.push_back(e.type);
            }
        }
    }
    using enum EventType;
    std::vector<EventType> order{EVENT_SKILL_USED, EVENT_HIT};
    if (breaks) order.insert(order.end(), {EVENT_BREAK, EVENT_ANOMALY_ATTACH_LOW_CHANCE});
    if (expected != Outcome::FailedFearRoll) order.push_back(EVENT_ANOMALY_APPLIED);
    if (fear) order.push_back(EVENT_CONTROLLED);
    order.push_back(EVENT_TAKE_DAMAGE);
    CHECK(observed == order, "1138 preserves hit, real break, selected anomaly, and red damage order");
    auto timers = decltype(ctx.abnormal_status_end_round){};
    if (expected != Outcome::FailedFearRoll) {
        const int id = fear ? kFear : kBurn;
        timers[kFoe][id] = round + kDuration;
        CHECK_EQ(events(ctx, begin, EVENT_ANOMALY_APPLIED, kOwner, kFoe, id), 1, "only the actual selected status lands");
        CHECK(ctx.has_active_abnormal_status(kFoe, id), "the true status remains live at the next decision");
    }
    CHECK(ctx.abnormal_status_end_round == timers, "raw slots distinguish Fear, failed Fear with no fallback, and no-break Burn");
    CHECK_EQ(burn_ticks(ctx, begin), breaks ? 0 : 1, "only no-break Burn deals a tick in the cast round");
    CHECK(red > 0 && ctx.getPet(kFoe).hp() == hp - red - (breaks ? 0 : kBurnTick),
          "actual HP separates the full carrier's red hit from the fallback tick");
    CHECK_EQ(ctx.getPet(kFoe).skills[1].pp, foe_pp - (fear ? 0 : 1),
             "Fear blocks the foe's action immediately, while Burn and failed Fear do not");
    return round + kDuration;
}

void compare(const BattleContext& wanted, const BattleContext& actual, const char* label) {
    Checkpoint(wanted).matches(actual, label);
    CHECK(wanted.abnormal_status_end_round == actual.abnormal_status_end_round, label);
    CHECK_EQ(wanted.rng().draw_count(), actual.rng().draw_count(), label);
}

void probe(auto& battle, int status, int end, bool live) {
    auto& ctx = battle.context();
    CHECK_EQ(ctx.roundCount, live ? end - 1 : end, "probe the last live round and then the exact end round");
    CHECK(ctx.has_active_abnormal_status(kFoe, status) == live, "active state uses a strict end-round boundary");
    const int hp = ctx.getPet(kFoe).hp();
    const int pp = ctx.getPet(kFoe).skills[1].pp;
    const auto begin = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::Skip);
    submit(battle, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    const bool burns = live && status == kBurn;
    const bool blocks = live && status == kFear;
    CHECK_EQ(burn_ticks(ctx, begin), burns ? 1 : 0, "only the live cloned Burn ticks");
    CHECK_EQ(ctx.getPet(kFoe).hp(), hp - (burns ? kBurnTick : 0), "probe HP reflects only the active Burn tick");
    CHECK_EQ(ctx.getPet(kFoe).skills[1].pp, pp - (blocks ? 0 : 1), "only the live cloned Fear suppresses the actual action");
    if (!blocks) {
        CHECK_EQ(static_cast<int>(ctx.ws.skill_power_view[kFoe]), burns ? 30 : 60,
                 "the real 10037 attack uses half power in Burn and normal power after expiry");
    }
    CHECK_EQ(events(ctx, begin, EventType::EVENT_ANOMALY_EXPIRED, -1, kFoe, status), live ? 0 : 1,
             "the end round clears the original status with one natural expiry event");
    CHECK_EQ(ctx.abnormal_status_end_round[kFoe][status], live ? end : 0, "the raw slot survives or clears at the same boundary");
}

void test_clone(Outcome expected, unsigned seed) {
    Source mother(fixture(), seed);
    Source direct(fixture(), seed);
    prepare(mother, expected == Outcome::Fear);
    prepare(direct, expected == Outcome::Fear);
    const int end = cast_1138(mother, expected);
    CHECK_EQ(cast_1138(direct, expected), end, "independent same-seed FSM reached the genuine status decision");
    const auto& root = mother.context();
    compare(root, direct.context(), "independent play reaches the same decision, including raw status and RNG");
    const int status = expected == Outcome::Fear ? kFear : kBurn;

    // MUT: omit only abnormal_status_end_round during this materialization.
    // The first assertion after the successfully materialized clone must fail.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][status], end,
             "1138 materialized clone lost the exact target abnormal_status_end_round");
    compare(root, replay, "1138 retained the status, ordered tape, PP, HP and RNG at the decision");
    const auto state = nlohmann::json::parse(replay.getFullStateJson());
    const auto& visible = state.at("player1").at("party").at(replay.on_stage[kFoe]).at("abnormalStates");
    CHECK(visible.size() == 1 && visible.at(0).at("id") == status && visible.at(0).at("remaining") == end - replay.roundCount,
          "the clone displays the exact active status and remaining duration");

    auto sibling = mother.clone();
    auto& other = sibling->context();
    compare(root, other, "both clones initially contain the same live status");
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kFoe], 1, "only the sibling switched out the affected pet");
    CHECK_EQ(other.abnormal_status_end_round[kFoe][status], 0, "the switch cleared only the sibling's status slot");
    CHECK_EQ(other.getPet(kFoe).hp(), kHp, "the sibling reserve did not inherit Burn or damage");
    compare(root, replay, "switching the sibling left replay parked");
    compare(root, direct.context(), "switching the sibling left direct play parked");
    CHECK_EQ(root.abnormal_status_end_round[kFoe][status], end, "sibling switch left the source's live slot intact");
    const Checkpoint parked(root), switched(other);
    const auto switched_timers = other.abnormal_status_end_round;

    for (bool live : {true, false}) {
        const Checkpoint before(direct.context());
        const auto direct_timers = direct.context().abnormal_status_end_round;
        probe(*fork, status, end, live);
        before.matches(direct.context(), "replay did not advance the independent control");
        CHECK(direct.context().abnormal_status_end_round == direct_timers, "replay did not mutate the direct raw slots");
        parked.matches(root, "replay did not advance the source");
        CHECK_EQ(root.abnormal_status_end_round[kFoe][status], end, "the source keeps the original raw status");
        switched.matches(other, "replay did not advance the switched sibling");
        CHECK(other.abnormal_status_end_round == switched_timers, "replay did not change the switched sibling's raw slots");
        probe(direct, status, end, live);
        compare(direct.context(), replay, "matched continuation preserves exact statuses, events, damage, PP and RNG");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone(Outcome::Fear, 42u);
    test_clone(Outcome::Burn, 42u);
    Source failed(fixture(), 1234u);
    prepare(failed, true);
    cast_1138(failed, Outcome::FailedFearRoll);
}
