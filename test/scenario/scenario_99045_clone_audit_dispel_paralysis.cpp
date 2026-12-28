// Effect 636: full SQLite move 18271 has only [636:0,0]. The native clause
// uses clear_stat_boosts, then the Modern anomaly primitive if it cleared a
// positive stage. Its ledgers are stat changes/boost loss, the Modern attempt
// flag, and the Paralysis timer; it adds no plugin storage or rule ticket.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kMove = 18271;
constexpr int kGrowl = 20002;
constexpr int kAgility = 20017;
constexpr int kBasic = 10037;
constexpr int kModernWard = 22240;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr int kPara = static_cast<int>(AbnormalStatusId::Paralysis);
constexpr int kDuration = 2;
constexpr unsigned int kSeed = 1234u;

enum class Outcome { Applied, NoBoost, Reflected };

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kGrowl, kBasic, kBasic, kBasic}, 300, 100, 1600);
    const auto foe = scenario::make_pet(2, "audit opponent", {kAgility, kBasic, kModernWard, kBasic, kBasic}, 90, 85, 1600);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 80, 1600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& active_pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_foe_levels(const BattleContext& ctx, int attack, int speed) {
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        const int expected = stat == kAttack ? attack : stat == kSpeed ? speed : 0;
        CHECK_EQ(ctx.ability_levels[kFoe][stat], expected, "authoritative foe level in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kFoe][stat], expected, "foe view agrees in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kCaster][stat], 0, "the caster's levels are untouched");
    }
}

int skill_uses(const BattleContext& ctx, std::size_t begin, int actor, int move) {
    return count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == actor && e.skill_id == move;
    });
}

int para_events(const BattleContext& ctx, std::size_t begin, EventType type, int actor, int target) {
    return count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == type && e.actor == actor && e.target == target && e.amount == kPara;
    });
}

void prepare(Source& battle, bool boost) {
    const auto& ctx = battle.context();
    const auto& move = active_pet(ctx, kCaster).skills[0];
    check_native(move, 636, {0, kPara});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 160 && move.accuracy == 95 &&
              move.must_hit && move.effectBranches().size() == 1 && move.carryEffects.empty(),
          "use the complete original 18271 attack and 636 payload");
    check_native(active_pet(ctx, kCaster).skills[1], 5, {kAttack, 100, -1});
    check_native(active_pet(ctx, kFoe).skills[0], 4, {kSpeed, 100, 2});
    const auto begin = ctx.tape_.samples().size();
    submit(battle, kCaster, Action::SelectSkill, 1);
    submit(battle, kFoe, boost ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(skill_uses(ctx, begin, kCaster, kGrowl), 1, "real Growl established the negative control stage");
    CHECK_EQ(skill_uses(ctx, begin, kFoe, kAgility), boost ? 1 : 0, "real Agility supplies the positive stage only when selected");
    check_foe_levels(ctx, -1, boost ? 2 : 0);
    CHECK_EQ(ctx.abnormal_status_end_round[kFoe][kPara], 0, "there was no preloaded Paralysis");
}

int cast(Source& battle, Outcome outcome) {
    const auto& ctx = battle.context();
    const bool cleared = outcome != Outcome::NoBoost;
    const bool landed = outcome == Outcome::Applied;
    const bool reflected = outcome == Outcome::Reflected;
    check_foe_levels(ctx, -1, cleared ? 2 : 0);
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const int pp = active_pet(ctx, kCaster).skills[0].pp;
    const int foe_pp = active_pet(ctx, kFoe).skills[1].pp;
    const int hp = active_pet(ctx, kFoe).hp();
    submit(battle, kCaster, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the original carrier completed a real round");
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "the dispel acts before the foe's chosen attack");
    CHECK_EQ(active_pet(ctx, kCaster).skills[0].pp, pp - 1, "the carrier actually spent PP");
    CHECK_EQ(skill_uses(ctx, begin, kCaster, kMove), 1, "the DB skill actually executed");
    check_foe_levels(ctx, -1, 0);
    CHECK(ctx.ws.anomaly_applied_by_opponent[kFoe] == cleared,
          "only a successful clear entered the Modern anomaly primitive, even if warded");

    enum Step { ClearStage, LoseBoost, Immuned, Apply, Control, Red };
    std::vector<Step> seen;
    int red = 0;
    const int afflicted = reflected ? kCaster : kFoe;
    const int source = reflected ? kFoe : kCaster;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_STAT_CHANGED) {
                CHECK(e.target == kFoe && e.stat_index == kSpeed && e.level_delta == -2 && e.level_after == 0,
                      "636 only removed the actual positive Speed stage, not the negative Attack stage");
                seen.push_back(ClearStage);
            } else if (e.type == EventType::EVENT_STAT_BOOSTS_LOST) {
                CHECK(e.actor == -1 && e.target == kFoe && e.amount == 1 && e.stat_loss_kind == 0,
                      "the original clear primitive reports one removed positive slot, not two levels");
                seen.push_back(LoseBoost);
            } else if (e.type == EventType::EVENT_ANOMALY_IMMUNED) {
                CHECK(e.actor == kCaster && e.target == kFoe && e.amount == kPara,
                      "the Modern ward intercepted the original Paralysis attempt");
                seen.push_back(Immuned);
            } else if (e.type == EventType::EVENT_ANOMALY_APPLIED) {
                CHECK(e.actor == source && e.target == afflicted && e.amount == kPara,
                      "Paralysis lands once on the expected side (only the reflected control reverses it)");
                seen.push_back(Apply);
            } else if (e.type == EventType::EVENT_CONTROLLED) {
                CHECK(e.actor == source && e.target == afflicted, "Paralysis is a control anomaly");
                seen.push_back(Control);
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kCaster && e.target == kFoe) {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount > 0,
                      "the real attack also lands positive red damage");
                red += e.amount;
                seen.push_back(Red);
            }
        }
    }
    std::vector<Step> expected;
    if (cleared) {
        expected = {ClearStage, LoseBoost};
        if (reflected) expected.push_back(Immuned);
        expected.push_back(Apply);
        expected.push_back(Control);
    }
    expected.push_back(Red);
    CHECK(seen == expected, "stage loss precedes Modern paralysis resolution, then the attack's red damage");
    CHECK_EQ(active_pet(ctx, kFoe).hp(), hp - red, "636 adds no separate HP damage segment");
    CHECK_EQ(skill_uses(ctx, begin, kFoe, kBasic), landed ? 0 : 1, "only landed foe Paralysis blocks its chosen attack");
    CHECK_EQ(active_pet(ctx, kFoe).skills[1].pp, foe_pp - (landed ? 0 : 1), "only an executed foe attack spends PP");
    CHECK_EQ(ctx.abnormal_status_end_round[kFoe][kPara], landed ? round + kDuration : 0, "foe's authoritative timer");
    CHECK_EQ(ctx.abnormal_status_end_round[kCaster][kPara], reflected ? round + kDuration : 0, "caster's authoritative timer");
    if (!reflected) CHECK(ctx.rule_center_.entries().empty(), "636 did not itself add a rule ticket");
    return round + kDuration;
}

void test_replay() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    prepare(mother, true);
    prepare(direct, true);
    const int end = cast(mother, Outcome::Applied);
    CHECK_EQ(cast(direct, Outcome::Applied), end, "independent FSM reached the identical live Paralysis decision");
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "same-seed source and independent FSM agree after successful 636");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kPara], end,
             "636 clone materialized the nonzero Paralysis timer in abnormal_status_end_round");
    CHECK(replay.has_active_abnormal_status(kFoe, kPara), "the copied timer is active at the real decision");
    parked.matches(replay, "post-636 clone matches the source and preserves its event history");
    const auto shown = nlohmann::json::parse(replay.getFullStateJson()).at("player1").at("party")
        .at(replay.on_stage[kFoe]).at("abnormalStates");
    CHECK(shown.size() == 1 && shown.at(0).at("id") == kPara && shown.at(0).at("remaining") == end - replay.roundCount,
          "the cloned decision exposes the exact remaining Paralysis duration");

    auto sibling = mother.clone();
    submit(*sibling, kCaster, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kFoe], 1, "only the sibling changed to the reserve");
    CHECK_EQ(switched.abnormal_status_end_round[kFoe][kPara], 0, "the switch cleared only that branch's old status");
    check_foe_levels(switched, 0, 0);
    parked.matches(ctx, "sibling switch did not change the mother");
    parked.matches(replay, "sibling switch did not change the live replay status");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "clone input did not advance independent play");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "matching inputs in clone and independent FSM");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "raw anomaly timer slots match after each input");
        parked.matches(ctx, "replaying through expiry left the mother parked");
        sibling_parked.matches(switched, "replaying through expiry left the switched sibling parked");
    };
    for (bool active : {true, false}) {
        CHECK_EQ(replay.roundCount, active ? end - 1 : end, "cross the exact active/inactive boundary");
        CHECK(replay.has_active_abnormal_status(kFoe, kPara) == active, "only the final live round is controlled");
        const auto begin = replay.tape_.samples().size();
        const int pp = active_pet(replay, kFoe).skills[1].pp;
        const int hp = active_pet(replay, kCaster).hp();
        both(kCaster, Action::Skip);
        both(kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        fresh_decision(direct.context());
        CHECK_EQ(skill_uses(replay, begin, kFoe, kBasic), active ? 0 : 1, "the foe can attack again at expiry");
        CHECK_EQ(active_pet(replay, kFoe).skills[1].pp, pp - (active ? 0 : 1), "only a real post-expiry attack spends PP");
        CHECK(active ? active_pet(replay, kCaster).hp() == hp : active_pet(replay, kCaster).hp() < hp,
              "only the real post-expiry attack lands red damage");
        CHECK_EQ(para_events(replay, begin, EventType::EVENT_ANOMALY_EXPIRED, -1, kFoe), active ? 0 : 1,
                 "Paralysis emits exactly one natural expiry after its final live round");
        CHECK_EQ(replay.abnormal_status_end_round[kFoe][kPara], active ? end : 0, "natural expiry clears the inactive raw slot");
    }
    CHECK(ctx.has_active_abnormal_status(kFoe, kPara), "the mother's Paralysis remains live at its parked decision");
}

void test_controls() {
    Source no_boost(fixture(), kSeed);
    prepare(no_boost, false);
    cast(no_boost, Outcome::NoBoost);

    Source warded(fixture(), kSeed);
    prepare(warded, true);
    const auto& ctx = warded.context();
    const auto& ward = active_pet(ctx, kFoe).skills[2];
    CHECK_EQ(ward.id, kModernWard, "use the original 22240 ward carrier");
    check_native(ward, 191, {3});
    submit(warded, kCaster, Action::Skip);
    submit(warded, kFoe, Action::SelectSkill, 2);
    fresh_decision(ctx);
    CHECK(ctx.rule_center_.has_reflect(kFoe) && ctx.is_immune_effect(kFoe, ImmunityType::ANOMALY,
              State::BATTLE_FIRST_SKILL_EFFECT, kPara, static_cast<int>(ImmunityTier::Modern)),
          "the real Modern-only ward is live before a real positive clear");
    cast(warded, Outcome::Reflected);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_replay();
    test_controls();
}
