// Effect 786: SQLite 19938 has only [786:2]. Its native clause calls the
// existing Modern random-anomaly primitive with the live all-status pool and
// two distinct picks. Seed 27896 gives Burn/Fear, then Frostbite/Weakness;
// this fixture does not prescribe which types should belong to a future pool.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 19938;
constexpr int kAttack = 10037;
constexpr int kHp = 1600;
constexpr int kTick = kHp / 8;
constexpr int kDuration = 2;
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);
constexpr int kFrost = static_cast<int>(AbnormalStatusId::Frostbite);
constexpr int kWeakness = static_cast<int>(AbnormalStatusId::Weakness);
constexpr unsigned int kSeed = 27896u;
constexpr std::array<int, 2> kFirst{kBurn, kFear};
constexpr std::array<int, 2> kSecond{kFrost, kWeakness};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack}, 220, 100, kHp);
    const auto foe = scenario::make_pet(2, "audit opponent", {kAttack, kAttack, kAttack, kAttack, kAttack}, 100, 90, kHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack}, 90, 80, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& active_pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carrier(const Skills& move) {
    const auto& effect = check_native(move, 786, {2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 140 && move.accuracy == 95 &&
              move.must_hit && move.maxPP == 5 && move.critical_strike_rate == 0 && move.carryEffects.empty() &&
              move.effectBranches().size() == 1 && effect.left_round == 0,
          "use the complete, original sure-hit 19938 with exactly one native clause");
}

void check_timers(const BattleContext& ctx, int end, const std::array<int, 2>& ids) {
    for (int status = 0; status < kOfficialAbnormalStatusSlotCount; ++status) {
        const bool picked = status == ids[0] || status == ids[1];
        CHECK_EQ(ctx.abnormal_status_end_round[kFoe][status], picked ? end : 0,
                 "only the two actual picks may write raw foe timers: " << status);
        CHECK(ctx.has_active_abnormal_status(kFoe, status) == (picked && ctx.roundCount < end),
              "the active status view follows each raw timer's exact boundary");
        CHECK_EQ(ctx.abnormal_status_end_round[kOwner][status], 0, "786 has no reflected or self application in this fixture");
    }
}

int skill_uses(const BattleContext& ctx, std::size_t begin, int side, int move) {
    return count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == side && e.skill_id == move;
    });
}

int tick_events(const BattleContext& ctx, std::size_t begin) {
    return count_events(ctx, begin, [](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.damage_kind != static_cast<int>(DamageKind::TRUE_DMG)) return false;
        CHECK(e.actor == kFoe && e.target == kFoe && e.amount == kTick &&
                  e.state == static_cast<int>(State::BATTLE_SECOND_ACTION_START),
              "the foe's Burn or Frostbite ticks for one eighth max HP at its action start");
        return true;
    });
}

void check_expiry(const BattleContext& ctx, std::size_t begin, bool expected) {
    std::vector<int> expired;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_ANOMALY_EXPIRED) continue;
            CHECK(e.actor == -1 && e.target == kFoe &&
                      e.state == static_cast<int>(State::BATTLE_ROUND_REDUCTION_ALL_ROUND_MINUS),
                  "only natural foe-status expiry is emitted at the round decrement timing");
            expired.push_back(e.amount);
        }
    }
    CHECK((expired == (expected ? std::vector{kBurn, kFear} : std::vector<int>{})),
          "Burn and Fear each expire once and only at the natural cleanup step");
}

int cast_random(auto& battle, bool second, auto&& advance) {
    const auto& ctx = battle.context();
    const int old_foe_hp = active_pet(ctx, kFoe).hp();
    const int old_owner_hp = active_pet(ctx, kOwner).hp();
    const int pp = active_pet(ctx, kOwner).skills[0].pp;
    const int foe_pp = active_pet(ctx, kFoe).skills[0].pp;
    const int round = ctx.roundCount;
    const auto begin = ctx.tape_.samples().size();
    const auto& expected = second ? kSecond : kFirst;
    CHECK(ctx.rule_center_.entries().empty(), "no fixture rule ticket overrides the native pool or blocks either pick");
    auto rng = ctx.rng();
    // Read-only oracle for the current unmodified pool: two suffix draws, no
    // accuracy/probability/crit draw, then physical red variance per attacker.
    auto pool = anomaly_pool_all();
    for (std::size_t index = 0; index < expected.size(); ++index) {
        const auto selected = index + static_cast<std::size_t>(rng.next()) % (pool.size() - index);
        std::swap(pool[index], pool[selected]);
        CHECK_EQ(pool[index], expected[index], "seeded draw picks the stated distinct anomaly in order");
    }
    CHECK(expected[0] != expected[1], "both native draws select different statuses without replacement");
    CHECK_EQ(217 + rng.next() % 39, second ? 254 : 248, "caster takes the variance draw after both picks");
    if (second) CHECK_EQ(217 + rng.next() % 39, 252, "the unblocked foe really consumes its own variance draw");

    advance(kOwner, Action::SelectSkill);
    advance(kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "one authentic 19938 cast completed one round");
    CHECK_EQ(active_pet(ctx, kOwner).skills[0].pp, pp - 1, "19938 spent exactly one use");
    CHECK_EQ(skill_uses(ctx, begin, kOwner, kMove), 1, "the actual DB carrier ran exactly once");
    CHECK_EQ(skill_uses(ctx, begin, kFoe, kAttack), second ? 1 : 0,
             "Fear blocks the first chosen foe attack; Frostbite and Weakness do not block the later one");
    CHECK_EQ(active_pet(ctx, kFoe).skills[0].pp, foe_pp - (second ? 1 : 0), "only an actual foe attack consumed PP");
    CHECK(ctx.rng().state() == rng.state() && ctx.rng().draw_count() == rng.draw_count(),
          "only the predicted in-battle draws were consumed");

    std::vector<int> applied;
    int controlled = 0;
    int owner_red = 0;
    int foe_red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_ANOMALY_APPLIED) {
                CHECK(e.actor == kOwner && e.target == kFoe && owner_red == 0,
                      "each pick lands on the actual target before carrier red damage");
                applied.push_back(e.amount);
            } else if (e.type == EventType::EVENT_CONTROLLED) {
                CHECK(e.actor == kOwner && e.target == kFoe && applied.size() == 2 && applied.back() == kFear,
                      "only Fear emitted a control event, after its own application");
                ++controlled;
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                CHECK(e.amount > 0, "both actual red segments must land positively");
                if (e.actor == kOwner && e.target == kFoe) {
                    CHECK(applied.size() == 2 && owner_red == 0, "exactly one caster red segment follows both applications");
                    owner_red = e.amount;
                } else if (e.actor == kFoe && e.target == kOwner) {
                    CHECK(foe_red == 0, "at most one foe red segment");
                    foe_red = e.amount;
                }
            }
        }
    }
    CHECK((applied == std::vector<int>{expected[0], expected[1]}), "both native picks landed in seeded selection order");
    CHECK_EQ(controlled, second ? 0 : 1, "control events reflect the actual kinds of the two picks");
    CHECK_EQ(tick_events(ctx, begin), 1, "each seeded pair contains exactly one action-start damage status");
    CHECK(owner_red > 0 && (second ? foe_red > 0 : foe_red == 0), "observe both red ledgers independently");
    CHECK_EQ(active_pet(ctx, kFoe).hp(), old_foe_hp - owner_red - kTick, "foe HP accounts for red and the anomaly tick separately");
    CHECK_EQ(active_pet(ctx, kOwner).hp(), old_owner_hp - foe_red, "owner HP changes only from an actual counterattack");
    check_timers(ctx, round + kDuration, expected);
    check_expiry(ctx, begin, second);
    return round + kDuration;
}

int first_cast(Source& source) {
    check_carrier(active_pet(source.context(), kOwner).skills[0]);
    check_timers(source.context(), 0, kFirst);
    return cast_random(source, false, [&](int side, Action action) { submit(source, side, action); });
}

void test_random_anomalies() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const int first_end = first_cast(mother);
    CHECK_EQ(first_cast(direct), first_end, "the independent seeded battle reached the same two active timers");
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent same-seed state at the first two-anomaly decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kBurn], first_end,
             "786 clone materialized the exact nonzero Burn timer in abnormal_status_end_round");
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kFear], first_end,
             "786 clone materialized the second distinct Fear timer in abnormal_status_end_round");
    check_timers(replay, first_end, kFirst);
    parked.matches(replay, "cloned decision retained both actual random picks and the tape");
    const auto statuses = nlohmann::json::parse(replay.getFullStateJson()).at("player1").at("party")
        .at(replay.on_stage[kFoe]).at("abnormalStates");
    CHECK_EQ(statuses.size(), 2u, "the cloned fullstate exposes both live anomalies");
    for (int id : kFirst) {
        CHECK(std::ranges::any_of(statuses, [&](const auto& e) {
            return e.at("id") == id && e.at("remaining") == first_end - replay.roundCount;
        }), "fullstate gives the exact remainder for selected anomaly " << id);
    }

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kFoe], 1, "only the sibling switched out the affected target");
    check_timers(switched, 0, kFirst);
    CHECK_EQ(active_pet(switched, kFoe).hp(), kHp, "the reserve inherited no Burn tick");
    parked.matches(ctx, "sibling switch did not touch the first two mother timers");
    parked.matches(replay, "sibling switch did not change the replay branch");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork input did not advance the independent FSM");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "same-seed independent FSM matches after each replay input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round &&
                  replay.rng().draw_count() == direct.context().rng().draw_count(),
              "raw timers and RNG draw history match independent replay");
        parked.matches(ctx, "replaying random picks never changes the mother's checkpoint");
        sibling_parked.matches(switched, "the replay never advances the switched sibling");
    };

    const auto begin = replay.tape_.samples().size();
    const int foe_hp = active_pet(replay, kFoe).hp();
    const int foe_pp = active_pet(replay, kFoe).skills[0].pp;
    const auto rng = replay.rng();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, first_end, "the first replay round crosses both timer boundaries");
    CHECK_EQ(active_pet(replay, kFoe).hp(), foe_hp - kTick, "copied Burn ticks once more in its last live round");
    CHECK_EQ(tick_events(replay, begin), 1, "the live Burn emits a self-attributed true segment");
    CHECK_EQ(active_pet(replay, kFoe).skills[0].pp, foe_pp, "copied Fear still prevents the selected skill from spending PP");
    CHECK_EQ(skill_uses(replay, begin, kFoe, kAttack), 0, "Fear blocked the action before skill execution");
    CHECK(replay.rng().state() == rng.state() && replay.rng().draw_count() == rng.draw_count(),
          "the blocked round consumed no RNG draws");
    check_expiry(replay, begin, false);
    check_timers(replay, first_end, kFirst); // Inactive at the decision, not yet cleared by end-round cleanup.

    cast_random(*fork, true, both);
    fresh_decision(direct.context());
    check_timers(ctx, first_end, kFirst);
    check_timers(switched, 0, kFirst);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_random_anomalies();
}
