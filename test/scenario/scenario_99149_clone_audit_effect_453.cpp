// Effect 453: full 16038 [453:0] applies Paralysis after a real boost
// clear. The genuine 28169 Modern ward can block Paralysis, not the clear.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 16038, kBoost = 20010, kWard = 28169, kBasic = 10037;
constexpr int kParalysis = static_cast<int>(AbnormalStatusId::Paralysis);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 4200);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBoost, kWard, kBasic, kBasic, kBasic}, 100, 100, 4200);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBoost, kWard, kBasic, kBasic, kBasic}, 80, 100, 4200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool boosted(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.ability_levels[kFoe], [](int level) { return level > 0; });
}

int paralysis(const BattleContext& ctx) { return ctx.get_abnormal_status_end_round(kFoe, kParalysis); }

int clear(auto& battle, bool expected_clear, bool warded) {
    const auto& ctx = battle.context();
    const int round = ctx.roundCount, pp = pet(ctx, kOwner).skills[0].pp;
    const int hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    CHECK(boosted(ctx) == expected_clear && !ctx.has_active_abnormal_status(kFoe, kParalysis),
          "the real precondition matches the expected clear, and the original target starts free of Paralysis");
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(!boosted(ctx) && pet(ctx, kFoe).hp() < hp && pet(ctx, kOwner).skills[0].pp == pp - 1,
          "the genuine PP-paid red hit leaves no positive stages, even if the original ward blocks its follow-up");
    const auto count = [&](EventType type) {
        return count_events(ctx, from, [&](const BattleEvent& e) {
            return e.type == type && e.actor == kOwner && e.target == kFoe && e.amount == kParalysis;
        });
    };
    CHECK_EQ(count(EventType::EVENT_ANOMALY_APPLIED), int(expected_clear && !warded), "only a real clear without a ward applies Paralysis");
    CHECK_EQ(count(EventType::EVENT_ANOMALY_IMMUNED), int(expected_clear && warded), "the actual Modern ward stopped only the application");
    const int end = expected_clear && !warded ? round + 2 : 0;
    CHECK_EQ(paralysis(ctx), end, "the real outcome has its exact original two-round raw timer or no timer at all");
    return end;
}

int prepare(Source& source, int foil) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 453, {kParalysis});
    check_native(pet(ctx, kFoe).skills[0], 4, {0, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.accuracy == 95 && !move.must_hit && move.priority == 1,
          "the whole original 16038 retains its real move and hit properties");
    if (foil >= 0) {
        submit(source, kOwner, Action::Skip);
        submit(source, kFoe, Action::SelectSkill, foil);
        fresh_decision(ctx);
    }
    CHECK_EQ(ctx.is_immune(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kParalysis), foil == 1,
             "only actual 28169 in the ward control gives a Modern anomaly barrier before the attack");
    return clear(source, foil >= 0, foil == 1);
}

void test_clear() {
    Source clean(fixture(), 1234u);
    Source warded(fixture(), 1234u);
    prepare(clean, -1);
    prepare(warded, 1);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int end = prepare(mother, 0);
    const int straight_end = prepare(direct, 0);
    CHECK_EQ(straight_end, end, "independent same-seed games reached the same authentic clear and Paralysis");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both games reached the real nondefault post-clear status decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(paralysis(replay), end, "453 clone materialized the actual clear-triggered Paralysis end-round");
    parked.matches(replay, "the branch copied the real status, cleared stages and damage tape");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && paralysis(other) == 0, "the genuine sibling switch clears only its own target's Paralysis");
    parked.matches(root, "the alternate pet did not clear the parked target's exact timer");
    parked.matches(replay, "the alternate pet left replay's real affected target unchanged");
    const Checkpoint switched(other);

    const auto matched = [&](auto play) {
        const Checkpoint control(direct.context());
        play(*fork);
        control.matches(direct.context(), "the branch cannot advance independent direct play");
        parked.matches(root, "replay action or expiry does not mutate the parked real status");
        switched.matches(other, "the alternate pet remained separate");
        play(direct);
        Checkpoint(direct.context()).matches(replay, "actual control, PP, HP, stages, buckets, RNG and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    for (bool blocked : {true, false}) {
        matched([&](auto& battle) {
            const auto& ctx = battle.context();
            const int pp = pet(ctx, kFoe).skills[2].pp;
            const int hp = pet(ctx, kOwner).hp();
            CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kParalysis), blocked, "the actual probe starts before or at the exact expiry");
            submit(battle, kOwner, Action::Skip);
            submit(battle, kFoe, Action::SelectSkill, 2);
            fresh_decision(ctx);
            CHECK_EQ(pet(ctx, kFoe).skills[2].pp, pp - int(!blocked), "genuinely paralyzed attacks don't spend PP; expired attacks do");
            CHECK(blocked ? pet(ctx, kOwner).hp() == hp : pet(ctx, kOwner).hp() < hp, "the actual red hit resumes after the real status expires");
        });
    }
    matched([](auto& battle) { clear(battle, false, false); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clear();
}
