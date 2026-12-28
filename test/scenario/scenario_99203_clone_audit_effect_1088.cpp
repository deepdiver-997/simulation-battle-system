// 1088 clone audit: run the exact 36927 [1088:350,3] runtime registration.
// Evidence: effect_info(1088), pure moves(36927), and scenario_1000 T1002.
// Land 349/350/>350 red through the natural hit gate, then ask whether the
// real, ON_STAGE DETECT callback still drains on a different original attack.
#include "clone_audit_harness.h"

#include <vector>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1088, kThreshold = 350, kDenom = 3;
constexpr int kCarrier = 36927, kFollow = 10033, kEnemy = 10037;
constexpr int kOwnerMax = 8000, kFoeMax = 3602, kDrain = kFoeMax / kDenom;
constexpr unsigned kSeed = 1234u;

ElfPet neutral_pet(int id, const char* name, int attack, int speed, int hp, int first, int second) {
    numerical_properties base{};
    base[NumericalPropertyIndex::PHYSICAL_ATTACK] = attack;
    base[NumericalPropertyIndex::SPECIAL_ATTACK] = attack;
    base[NumericalPropertyIndex::DEFENSE] = 100;
    base[NumericalPropertyIndex::SPECIAL_DEFENSE] = 100;
    base[NumericalPropertyIndex::SPEED] = speed;
    base[NumericalPropertyIndex::HP] = hp;
    std::array<Skills, 5> skills{Skills(first), Skills(second), Skills(kEnemy),
                                 Skills(kEnemy), Skills(kEnemy)};
    // 12-25 包把攻击技基础暴击 0→1/16；本文件的定标掷骰模型按审计家族钉零惯例统计，
    // DB 真值由下面的 Skills(kEnemy)/Skills(kCarrier) 直构断言核对。
    for (Skills& s : skills) s.critical_strike_rate = 0.0f;
    return ElfPet(id, name, {0, 0}, Gender::NONE, {}, {}, base, hp, 0, false, std::move(skills));
}

std::array<SeerRobot, 2> fixture(int attack) {
    const auto owner = neutral_pet(1, "audit 1088 owner", attack, 200, kOwnerMax, kCarrier, kFollow);
    const auto reserve = neutral_pet(2, "audit 1088 reserve", attack, 200, kOwnerMax, kEnemy, kFollow);
    const auto foe = neutral_pet(3, "audit 1088 enemy", 3200, 100, kFoeMax, kEnemy, kFollow);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

auto stages_of(const BattleContext& ctx) {
    return std::array{std::to_array(ctx.ability_levels[0]), std::to_array(ctx.ability_levels[1])};
}

struct Exact {
    Checkpoint base;
    decltype(stages_of(std::declval<const BattleContext&>())) stages;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    std::array<int, 2> epochs;
    explicit Exact(const BattleContext& ctx)
        : base(ctx), stages(stages_of(ctx)), timers(ctx.abnormal_status_end_round),
          rng(cursor(ctx)), epochs(std::to_array(ctx.pipeline_valid_id)) {}
    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(stages_of(ctx) == stages && ctx.abnormal_status_end_round == timers &&
                  cursor(ctx) == rng && std::to_array(ctx.pipeline_valid_id) == epochs,
              label << ": raw stages, timers, pipeline epochs and RNG draw count");
    }
};

void turn(auto& game, Action a, int own_slot, Action b) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game, kOwner, a, own_slot);
    submit(game, kFoe, b);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "real committed choices advance one decision");
}

struct Event {
    EventType type;
    int actor, target, kind, amount;
    bool operator==(const Event&) const = default;
};

std::vector<Event> hp_events(const BattleContext& ctx, std::size_t from) {
    std::vector<Event> result;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE || e.type == EventType::EVENT_HEAL_RESTORED) {
                result.push_back({e.type, e.actor, e.target,
                                  e.type == EventType::EVENT_TAKE_DAMAGE ? e.damage_kind : -1, e.amount});
            }
        }
    }
    return result;
}

Event damage(int actor, int target, DamageKind kind, int amount) {
    return {EventType::EVENT_TAKE_DAMAGE, actor, target, int(kind), amount};
}

int wound(auto& game, bool switch_owner = false) {
    const auto& ctx = game.context();
    const int slot = switch_owner ? 1 : ctx.on_stage[kOwner];
    const auto& basic = pet(ctx, kFoe).skills[0];
    CHECK(basic.id == kEnemy && basic.type == SkillType::Physical && basic.power == 60 && basic.must_hit &&
              basic.critical_strike_rate == 0 && Skills(kEnemy).critical_strike_rate == 6.25f &&
              basic.effectBranches().empty() && basic.carryEffects.empty(),
          "the original enemy attack supplies missing HP without a side effect (12-25 DB base crit 1/16, ctx pinned 0)");
    const int pp = basic.pp, hp = ctx.seerRobot[kOwner].elfPets[slot].hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next(); // natural red variance; the real enemy attack is natively must-hit
    turn(game, switch_owner ? Action::ChoosePet : Action::Skip, slot, Action::SelectSkill);
    const int actual = hp - pet(ctx, kOwner).hp();
    CHECK(ctx.on_stage[kOwner] == slot && actual > kDrain && basic.pp == pp - 1 &&
              (cursor(ctx) == std::pair{witness.state(), witness.draw_count()}),
          "the real attack wounds the selected owner by more than one full drain and spends PP");
    const std::vector expected{damage(kFoe, kOwner, DamageKind::NORMAL, actual)};
    CHECK(hp_events(ctx, from) == expected, "the enemy wound has precisely its original normal damage event");
    return actual;
}

struct Shot {
    int red, fixed, heal, accuracy, variance;
    bool operator==(const Shot&) const = default;
};

Shot strike(auto& game, bool carrier, int expected_red, int expected_drain, const char* label) {
    const auto& ctx = game.context();
    const int slot = carrier ? 0 : 1;
    const auto& move = pet(ctx, kOwner).skills[slot];
    if (carrier) {
        check_native(move, kEffect, {kThreshold, kDenom});
        CHECK(move.id == kCarrier && move.type == SkillType::Physical && move.power == 140 &&
                  move.accuracy == 95 && !move.must_hit && move.priority == 0 && move.maxPP == 5 &&
                  move.critical_strike_rate == 0 && Skills(kCarrier).critical_strike_rate == 6.25f && move.carryEffects.empty(),
              "original 36927 retains physical 140, natural 95%, priority 0, 5 PP (12-25 DB base crit 1/16, ctx pinned 0)");
    } else {
        CHECK(move.id == kFollow && move.type == SkillType::Physical && move.power == 120 &&
                  move.accuracy == 100 && !move.must_hit && move.priority == 0 &&
                  move.critical_strike_rate == 0 && Skills(kFollow).critical_strike_rate == 6.25f && move.effectBranches().empty() && move.carryEffects.empty(),
              "the unrelated original follow-up cannot register or recreate 1088");
    }
    const int own = pet(ctx, kOwner).hp(), foe = pet(ctx, kFoe).hp(), pp = move.pp;
    CHECK(kOwnerMax - own > kDrain && foe > expected_red + kDrain,
          "genuine missing HP and target HP leave room for the uncapped effect and red");
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next() % 100;
    const int variance = 217 + witness.next() % 39;
    CHECK(accuracy < move.accuracy, "the selected seed passes the natural unchanged accuracy gate");
    turn(game, Action::SelectSkill, slot, Action::Skip);
    CHECK(move.pp == pp - 1 && (cursor(ctx) == std::pair{witness.state(), witness.draw_count()}),
          "one original PP, accuracy roll and variance roll reconcile");
    const auto& ledger = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
    CHECK(ledger.valid && ledger.actor == kOwner && ledger.kind == int(DamageKind::NORMAL) &&
              ledger.amount == expected_red && ctx.resolvedDamage.final == expected_red,
          label << ": genuine landed red must be exactly " << expected_red << " (got " << ledger.amount << ')');
    const int fixed = foe - pet(ctx, kFoe).hp() - ledger.amount;
    const int heal = pet(ctx, kOwner).hp() - own;
    CHECK_EQ(fixed, expected_drain, label << ": original 1088 fixed HP debit on top of red");
    CHECK_EQ(heal, expected_drain, label << ": original 1088 actual heal");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], heal, "workspace reports actual healing, not a predicted amount");
    std::vector<Event> expected;
    if (expected_drain) {
        expected.push_back(damage(kOwner, kFoe, DamageKind::FIXED, expected_drain));
        expected.push_back({EventType::EVENT_HEAL_RESTORED, -1, kOwner, -1, expected_drain});
    }
    expected.push_back(damage(kOwner, kFoe, DamageKind::NORMAL, expected_red));
    CHECK(hp_events(ctx, from) == expected, label << ": original fixed/heal events precede the landed red event");
    std::cout << label << ": accuracy=" << accuracy << " variance=" << variance << " red=" << ledger.amount
              << " fixed=" << fixed << " heal=" << heal << std::endl;
    return {ledger.amount, fixed, heal, accuracy, variance};
}

void test() {
    Source mother(fixture(475), kSeed), direct(fixture(475), kSeed);
    Source below(fixture(334), kSeed), equal(fixture(335), kSeed);
    const int gap = wound(mother);
    CHECK(wound(direct) == gap && wound(below) == gap && wound(equal) == gap,
          "the real enemy wound and RNG setup agree across all three thresholds");
    const auto low = strike(below, true, 349, 0, "1088 below threshold");
    const auto edge = strike(equal, true, 350, 0, "1088 exactly at threshold");
    const auto opening = strike(mother, true, 496, kDrain, "1088 above threshold");
    CHECK(opening == strike(direct, true, 496, kDrain, "1088 independent opening") &&
              low.accuracy == edge.accuracy && edge.accuracy == opening.accuracy &&
              low.variance == edge.variance && edge.variance == opening.variance,
          "the same live hit and variance rolls isolate the strict red threshold");

    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "independent source decision after actual drain");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(pet(replay, kOwner).hp() == kOwnerMax - gap + opening.heal &&
              pet(replay, kFoe).hp() == kFoeMax - opening.red - opening.fixed &&
              pet(replay, kOwner).skills[0].pp == 4 && replay.ws.last_heal_amount[kOwner] == opening.heal,
          "1088 clone retains the already landed red, separate debit, healing, and actual PP");
    parked.matches(replay, "clone admitted with the genuine landed history");
    std::cout << "1088 clone admitted after actual 36927" << std::endl;

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto next_wound = wound(*sibling, true);
    CHECK(other.pipeline_valid_id[kOwner] != root.pipeline_valid_id[kOwner],
          "an actual owner switch invalidates the ON_STAGE registration epoch");
    const auto alternate = strike(*sibling, false, 469, 0, "1088 switched owner does not inherit drain");
    CHECK(other.seerRobot[kOwner].elfPets[0].hp() == pet(root, kOwner).hp() &&
              other.seerRobot[kOwner].elfPets[0].skills[0].pp == 4,
          "divergent sibling does not change the switched-out owner's landed HP and PP");
    const Exact switched(other);
    parked.matches(root, "sibling leaves live source parked");
    parked.matches(replay, "sibling leaves replay parked");

    CHECK_EQ(wound(*fork), next_wound, "same real opposing move wounds the unswitched clone");
    parked.matches(direct.context(), "clone wound cannot change independent game");
    CHECK_EQ(wound(direct), next_wound, "independent real wound matches the clone");
    Exact(direct.context()).matches(replay, "copied and independently played incoming red match");
    const auto carried = strike(*fork, false, 469, kDrain, "1088 clone's retained DETECT callback");
    const auto actual = strike(direct, false, 469, kDrain, "1088 independent retained DETECT callback");
    CHECK(carried == actual && carried.red == alternate.red && carried.accuracy == alternate.accuracy &&
              carried.variance == alternate.variance && pet(replay, kOwner).skills[0].pp == 4,
          "only the retained callback explains recovery on an unchanged follow-up after admission");
    Exact(direct.context()).matches(replay, "exact continued real HP, PP, stages, timers, buckets, RNG and tape");
    parked.matches(root, "paired continuation leaves source decision untouched");
    switched.matches(other, "paired continuation leaves switched sibling untouched");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
    std::cout << "scenario_99203 PASS (1088 native threshold and copied DETECT)" << std::endl;
}
