// 1054: complete 30478 [1054:7] reverses a real negative Attack stage,
// then applies Fatigue. A nonnegative caster does not apply the status.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 30478, kGrowl = 20002, kBasic = 10037;
constexpr int kFatigue = int(AbnormalStatusId::Fatigue);
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 160, 6000);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 160, 6000);
    const auto foe = scenario::make_pet(3, "audit target", {kGrowl, kBasic, kBasic, kBasic, kBasic}, 100, 130, 8000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int end(const BattleContext& ctx) { return ctx.get_abnormal_status_end_round(kFoe, kFatigue); }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

void turn(auto& game, Action a, int own_slot, Action b, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game, kOwner, a, own_slot);
    submit(game, kFoe, b, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real input pair advances one decision");
}

void growl(auto& game, int stage) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kFoe).skills[0];
    check_native(move, 5, {0,100,-1});
    CHECK(move.id == kGrowl && move.accuracy == 100 && !move.must_hit &&
              ctx.ability_levels[kOwner][0] == stage + 1, "actual Growl targets the genuine existing owner stage");
    const int pp = move.pp;
    const auto draws = ctx.rng().draw_count(), from = std::uint64_t(ctx.tape_.samples().size());
    turn(game, Action::Skip, 0, Action::SelectSkill);
    CHECK(move.pp == pp - 1 && ctx.rng().draw_count() == draws + 1 && ctx.ability_levels[kOwner][0] == stage,
          "actual Growl spends one natural accuracy draw and writes the new stage");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == 0 && e.level_after == stage;
    }), 1, "the real negative delta and resulting stage appear in tape");
}

struct Shot { int end, red, incoming; bool operator==(const Shot&) const = default; };

Shot cast(auto& game, int before) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& probe = pet(ctx, kFoe).skills[1];
    check_native(move, 1054, {kFatigue});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 95 && move.must_hit &&
              move.priority == 1 && move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),
          "original real 30478 keeps its hit gate, power, priority and finite PP");
    const int round = ctx.roundCount, pp = move.pp, foe_pp = probe.pp, own_hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    const bool reversed = before < 0;
    CHECK(ctx.ability_levels[kOwner][0] == before && !ctx.has_active_abnormal_status(kFoe, kFatigue),
          "the tested caster has the expected real stage and target no prior active Fatigue");
    turn(game, Action::SelectSkill, 0, Action::SelectSkill, 1);
    const int incoming = own_hp - pet(ctx, kOwner).hp(), red = foe_hp - pet(ctx, kFoe).hp();
    CHECK(move.pp == pp - 1 && red > 0 && !ctx.is_second_mover(kOwner) && ctx.ability_levels[kOwner][0] == std::abs(before),
          "the actual faster carrier lands red and flips only the real negative stage");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == 0 && e.level_after == -before;
    }), int(reversed), "no successful reversal without a negative level");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kFatigue;
    }), int(reversed), "only actual successful reversal applies one round of native Fatigue");
    CHECK(end(ctx) == (reversed ? round + 1 : 0) && !ctx.has_active_abnormal_status(kFoe, kFatigue),
          "the raw one-round expiry survives the decision but does not cover the next move");
    CHECK(probe.pp == foe_pp - int(!reversed) && (reversed ? incoming == 0 : incoming > 0) &&
              ctx.rng().draw_count() == draws + 1u + unsigned(!reversed),
          "the actual same-round second attack loses no PP and deals no damage only when initially fatigued");
    std::cout << "1054: round=" << round << " before=" << before << " after=" << ctx.ability_levels[kOwner][0]
              << " rawEnd=" << end(ctx) << " red=" << red << " incoming=" << incoming << std::endl;
    return {end(ctx), red, incoming};
}

struct Exact {
    Checkpoint full;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : full(ctx), timers(ctx.abnormal_status_end_round), rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx, const char* label) const {
        full.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers && cursor(ctx) == rng, label << ": raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(), kSeed), direct(fixture(), kSeed), flat(fixture(), kSeed);
    growl(mother, -1);
    growl(direct, -1);
    turn(flat, Action::Skip, 0, Action::Skip);
    const auto opening = cast(mother, -1);
    CHECK(opening == cast(direct, -1), "independent same-seed natural reversal matches");
    CHECK(cast(flat, 0).incoming > 0, "the unchanged carrier on neutral stats admits the genuine opposing attack");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "independent play already contains this real stage and raw expiry");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][0], 1, "1054 clone retains the authentic reversed Attack stage");
    CHECK_EQ(end(replay), opening.end, "1054 clone retains the authentic raw Fatigue expiry");
    parked.matches(replay, "the post-reversal decision has actually been materialized");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling, Action::ChoosePet, 1, Action::Skip);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][0] == 0, "the real alternate owner has no inherited gate stage");
    cast(*sibling, 0);
    const Exact switched(other);
    parked.matches(root, "actual alternate roster selection leaves the source parked");
    parked.matches(replay, "actual alternate roster selection leaves replay parked");
    const auto paired = [&](auto action) {
        const Exact before(direct.context());
        action(*fork);
        before.matches(direct.context(), "clone continuation leaves independent straight play parked");
        action(direct);
        Exact(direct.context()).matches(replay, "independent play reconciles HP, PP, exact stages, raw timers, buckets and tape");
        parked.matches(root, "continuation cannot advance the original decision");
        switched.matches(other, "continuation cannot advance the alternate actual fighter");
    };
    paired([](auto& f) { cast(f, 1); });
    paired([](auto& f) { growl(f, 0); });
    paired([](auto& f) { growl(f, -1); });
    paired([](auto& f) { cast(f, -1); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
