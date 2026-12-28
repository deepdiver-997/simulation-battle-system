// Effect 1047: full DB move 31344 [1047:70,8,3]. A landed Sleep suppresses
// the drain; a failed proc and a winning proc blocked by a Modern ward both
// take the same fixed-damage/healing fallback.
#include "clone_audit_harness.h"

#include <abnormal-system/abnormal-types.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 31344, kBasic = 10037, kWard = 28169;
constexpr int kEffect = 1047, kSleep = static_cast<int>(AbnormalStatusId::Sleep);
constexpr int kOwnerMax = 9000, kFoeMax = 9002, kOwnerStart = 2000, kFoeStart = 8500;
constexpr int kReserveHp = 8000;
// The unchanged 95%-accuracy moves hit at this seed. The opening 70% gate
// wins, while the next cast after natural Sleep expiry and the foe's hit loses.
constexpr unsigned kSeed = 1238u;

enum class Proc { Landed, FailedRoll, Immune };

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kOwnerMax);
    owner.hp() = kOwnerStart;
    auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kWard, kBasic, kBasic, kBasic}, 100, 100, kFoeMax);
    foe.hp() = kFoeStart;
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kReserveHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int sleep_end(const BattleContext& ctx) { return ctx.get_abnormal_status_end_round(kFoe, kSleep); }

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& effect = check_native(move, kEffect, {70, kSleep, 3});
    CHECK((move.id == kMove && move.type == SkillType::Special && move.element[0] == 21 && move.element[1] == 0 &&
           move.power == 150 && move.accuracy == 95 && !move.must_hit && move.priority == 0 && move.maxPP == 5 &&
           move.critical_strike_rate == 0.0f && effect.args.owned_int_args == std::vector{kOwner, kFoe, 70, 8, 3}),
          "the actual complete single-clause carrier and its original chance, Sleep ID, and divisor are unchanged");
}

void turn(auto& game, Action owner, Action foe, int foe_index = 0) {
    const int round = game.context().roundCount;
    submit(game, kOwner, owner);
    submit(game, kFoe, foe, foe_index);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "the submitted actions resolved one real round");
}

int attack(auto& game, Proc expected) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    const auto begin = ctx.tape_.samples().size();
    const int owner_hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp();
    const int pp = pet(ctx, kOwner).skills[0].pp, foe_pp = pet(ctx, kFoe).skills[0].pp;
    const int max_hp = pet(ctx, kFoe).numericalBase[NumericalPropertyIndex::HP];
    CHECK(!ctx.has_any_active_abnormal_status(kFoe) && sleep_end(ctx) == 0 && max_hp == kFoeMax,
          "each 1047 cast starts with the clean original target, not a status refresh");
    turn(game, Action::SelectSkill, Action::Skip);
    int red = 0, fixed = 0, heal = 0, applied = 0, immuned = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.actor == kOwner && e.target == kFoe) {
                if (e.type == EventType::EVENT_TAKE_DAMAGE) {
                    if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
                    else {
                        CHECK_EQ(e.damage_kind, static_cast<int>(DamageKind::FIXED), "1047 drains as fixed damage, never as red");
                        fixed += e.amount;
                    }
                }
                if (e.type == EventType::EVENT_ANOMALY_APPLIED && e.amount == kSleep) ++applied;
                if (e.type == EventType::EVENT_ANOMALY_IMMUNED && e.amount == kSleep) ++immuned;
                CHECK(e.type != EventType::EVENT_ANOMALY_RESISTED, "the clean fixture did not substitute resistance for a failed roll");
            }
            if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) heal += e.amount;
        }
    }
    CHECK(red > 0 && red == ctx.ws.raw_attack_damage[kOwner] && pet(ctx, kOwner).skills[0].pp == pp - 1 &&
              pet(ctx, kFoe).skills[0].pp == foe_pp,
          "the genuine 95%-accurate attack landed red damage and only its PP was spent");
    const bool landed = expected == Proc::Landed;
    const int drain = landed ? 0 : max_hp / 3;
    const int recovery = std::min(kOwnerMax - owner_hp, drain);
    CHECK_EQ(applied, int(landed), "only a successful Modern proc emits Sleep applied");
    CHECK_EQ(immuned, int(expected == Proc::Immune), "only a winning roll stopped by the Modern ward emits Sleep immuned");
    CHECK_EQ(sleep_end(ctx), landed ? round + 2 : 0, "Sleep uses the authentic two-round timer only on successful application");
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kSleep), landed, "the outcome agrees with the live Sleep slot");
    CHECK(fixed == drain && heal == recovery && pet(ctx, kOwner).hp() == owner_hp + recovery &&
              pet(ctx, kFoe).hp() == foe_hp - red - drain && pet(ctx, kFoe).hp() > 0,
          "reconcile real red, max-HP/3 fixed damage, recovery, and both ending HPs without overkill");
    if (recovery > 0) CHECK_EQ(ctx.ws.last_heal_amount[kOwner], recovery, "the recorded recovery agrees with the HP gain and heal event");
    return red;
}

void foe_attack(auto& game, bool sleeping) {
    const auto& ctx = game.context();
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kSleep), sleeping, "the actual action starts with the expected control state");
    const int pp = pet(ctx, kFoe).skills[0].pp, hp = pet(ctx, kOwner).hp();
    const auto begin = ctx.tape_.samples().size();
    turn(game, Action::Skip, Action::SelectSkill);
    int red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
                e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
        }
    }
    CHECK((sleeping ? red == 0 : red > 0) && pet(ctx, kOwner).hp() == hp - red &&
              pet(ctx, kFoe).skills[0].pp == pp - int(!sleeping),
          "a real 10037 attempt is denied by Sleep; a waking foe spends PP and deals its real red damage");
}

void match(const BattleContext& expected, const BattleContext& actual, const char* label) {
    CHECK(expected.abnormal_status_end_round == actual.abnormal_status_end_round, label << ": raw status timers differ");
    Checkpoint(expected).matches(actual, label);
}

void test_sleep_and_failed_roll() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    check_carrier(root);
    const int opening_red = attack(mother, Proc::Landed);
    CHECK_EQ(attack(direct, Proc::Landed), opening_red, "independent openings deal the same actual red damage");
    match(root, direct.context(), "independent openings reached the same sleeping decision");
    const Checkpoint parked(root);
    const int end = sleep_end(root);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(end > root.roundCount && sleep_end(replay) == end && replay.has_active_abnormal_status(kFoe, kSleep),
          "1047 clone materialized the live nondefault Sleep end-round");
    match(root, replay, "fork retains the genuine damage, PP, Sleep, RNG and tape");

    auto sibling = mother.clone();
    auto& other = sibling->context();
    turn(*sibling, Action::Skip, Action::ChoosePet, 1);
    CHECK(other.on_stage[kFoe] == 1 && sleep_end(other) == 0 && pet(other, kFoe).hp() == kReserveHp &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root, kFoe).hp() && sleep_end(root) == end,
          "the alternate switch clears Sleep only there and preserves both pets' actual HP");
    foe_attack(*sibling, false);
    const Checkpoint switched(other);
    parked.matches(root, "switch and reserve attack left the parked source alone");
    match(root, replay, "switch and reserve attack left the replay's Sleep and HP alone");

    const auto both = [&](auto act, const char* label) {
        const Checkpoint control(direct.context());
        act(*fork);
        CHECK_EQ(sleep_end(root), end, "the parked raw timer never advances");
        parked.matches(root, "replay cannot mutate the parked source");
        control.matches(direct.context(), "only the clone advanced so far");
        switched.matches(other, "replay cannot mutate the switched sibling");
        act(direct);
        match(direct.context(), replay, label);
    };
    const auto from = replay.tape_.samples().size();
    both([](auto& b) { foe_attack(b, true); }, "the real sleeping attack denial agrees");
    while (sleep_end(replay) != 0 && replay.roundCount <= end) {
        both([](auto& b) { turn(b, Action::Skip, Action::Skip); }, "natural expiration advances identically");
    }
    CHECK_EQ(sleep_end(replay), 0, "the timer was cleared by natural expiration, not by a switch or waking hit");
    CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_EXPIRED && e.actor == -1 && e.target == kFoe && e.amount == kSleep;
    }), 1, "Sleep had exactly one natural expiry event");
    both([](auto& b) { foe_attack(b, false); }, "the original foe recovers its actual attack");
    both([](auto& b) { attack(b, Proc::FailedRoll); }, "the natural failed proc gives the same fixed drain on both paths");
}

bool ward(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.rule_center_.entries(), [](const RuleTicket& t) {
        return t.target == kFoe && t.category == RuleCategory::IMMUNE && t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
               t.tier == static_cast<int>(ImmunityTier::Modern) && t.remaining_counts == 1;
    });
}

void test_modern_immunity() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    check_carrier(mother.context());
    for (auto* duel : {&mother, &direct}) {
        const auto& ctx = duel->context();
        const auto& ward_move = pet(ctx, kFoe).skills[1];
        CHECK(ward_move.id == kWard && ward_move.effectBranches().at(SkillExecResult::HIT).size() == 3,
              "the complete real 28169 includes its Modern ward and both companion effects");
        const int pp = ward_move.pp;
        turn(*duel, Action::Skip, Action::SelectSkill, 1);
        CHECK(ward_move.pp == pp - 1 && ward(ctx), "the opposing genuine move spent PP and granted the Modern ward");
    }
    auto ward_fork = mother.clone();
    auto& replay = ward_fork->context();
    CHECK(ward(replay), "the data-only Modern Sleep ward was copied before use");
    const Checkpoint parked(mother.context());
    match(direct.context(), replay, "same-seed direct and cloned warded decisions");
    const int red = attack(*ward_fork, Proc::Immune);
    CHECK_EQ(attack(direct, Proc::Immune), red, "the genuine warded red attack and fallback agree with independent play");
    CHECK(!ward(replay) && !ward(direct.context()) && ward(mother.context()), "the winning Modern attempts consume only their own one-use ward");
    match(direct.context(), replay, "Modern immunity takes the same drain fallback in direct play and the clone");
    foe_attack(*ward_fork, false);
    foe_attack(direct, false);
    match(direct.context(), replay, "an immuned target never lost its action and the next played round still agrees");
    parked.matches(mother.context(), "the two warded replay rounds left their source unchanged");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_sleep_and_failed_roll();
    test_modern_immunity();
}
