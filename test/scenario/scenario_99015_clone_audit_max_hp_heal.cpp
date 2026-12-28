// Effect 43: DB move 20309 (sole [43:3]). Its max-HP fraction goes
// through heal_impl, which records the actual gain rather than the request.
// Clone after a full fraction landed, then heal a smaller deficit and no deficit.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kHeal = 20309;
constexpr int kAttack = 10037;
constexpr int kMaxHp = 1201;
constexpr int kDenom = 3;
constexpr int kFraction = kMaxHp / kDenom;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kHeal, kAttack, kAttack, kAttack, kAttack}, 200, 100, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 100, 700, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

int hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].hp();
}

void check_amount(const BattleContext& ctx, int expected) {
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], expected, "43's exact actual heal amount survives to the decision");
    CHECK_EQ(ctx.ws.last_heal_amount[kFoe], 0, "the heal did not write the other side's ledger");
}

void check_event(const BattleContext& ctx, std::size_t begin, int amount) {
    int seen = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type == EventType::EVENT_HEAL_RESTORED) {
                ++seen;
                CHECK(event.actor == -1 && event.target == kOwner && event.amount == amount,
                      "the sole heal event recorded the actual gain on the caster");
            }
        }
    }
    CHECK_EQ(seen, amount > 0 ? 1 : 0, "zero gain must not emit a restoration event");
}

int first_heal(Source& battle) {
    auto& ctx = battle.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    const int pp = move.pp;
    check_native(move, 43, {kDenom});
    for (int i = 0; i < 8 && kMaxHp - hp(ctx, kOwner) <= kFraction; ++i) {
        const int before = hp(ctx, kOwner);
        submit(battle, kOwner, Action::Skip);
        submit(battle, kFoe, Action::SelectSkill);
        fresh_decision(ctx);
        CHECK(hp(ctx, kOwner) < before, "actual DB attack opened the deficit");
    }
    const int wounded = hp(ctx, kOwner);
    const int deficit = kMaxHp - wounded;
    CHECK(deficit > kFraction && deficit < 2 * kFraction,
          "first heal takes a full fraction, next heal is clamped by a smaller deficit");
    const auto begin = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    check_amount(ctx, kFraction);
    check_event(ctx, begin, kFraction);
    CHECK_EQ(hp(ctx, kOwner), wounded + kFraction, "43 healed a truncated fraction of maximum HP");
    CHECK_EQ(hp(ctx, kFoe), kMaxHp, "the opponent did not take damage from the heal");
    CHECK_EQ(move.pp, pp - 1, "the original healing move spent PP");
    return kMaxHp - hp(ctx, kOwner);
}

void test_max_hp_heal() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    auto& ctx = mother.context();
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const int missing = first_heal(mother);
    CHECK_EQ(first_heal(direct), missing, "direct play reached the same partially healed HP");
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "direct decision after the heal");
    auto fork = mother.clone();
    check_amount(fork->context(), kFraction);
    parked.matches(fork->context(), "clone after actual HP restoration");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(sibling->context());
    CHECK(hp(sibling->context(), kOwner) < hp(ctx, kOwner), "only the sibling suffered another hit");
    check_amount(sibling->context(), 0);
    parked.matches(ctx, "the sibling's attack did not reach the source");
    parked.matches(fork->context(), "the sibling's attack did not reach the replay fork");
    check_amount(ctx, kFraction);
    check_amount(fork->context(), kFraction);
    const Checkpoint sibling_parked(sibling->context());

    auto& replay = fork->context();
    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork input did not advance the direct battle");
        parked.matches(ctx, "source stayed at the initial heal decision");
        check_amount(ctx, kFraction);
        sibling_parked.matches(sibling->context(), "sibling stayed at its own decision");
        check_amount(sibling->context(), 0);
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "following the same inputs as the direct battle");
        check_amount(replay, direct.context().ws.last_heal_amount[kOwner]);
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round,
              "all anomaly timer slots match direct play");
    };
    auto begin = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_amount(replay, 0);
    check_event(replay, begin, 0);
    CHECK_EQ(hp(replay, kOwner), kMaxHp - missing, "resetting the ledger did not undo the first heal");

    begin = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK_EQ(hp(replay, kOwner), kMaxHp, "healing is capped at max HP");
    check_amount(replay, missing);
    check_event(replay, begin, missing);

    begin = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_amount(replay, 0);
    check_event(replay, begin, 0);
    CHECK_EQ(hp(replay, kOwner), kMaxHp, "the full-health cast does not heal");
    CHECK_EQ(replay.getPet(kOwner).skills[0].pp, pp - 3, "all three DB casts spent PP including the no-op");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_max_hp_heal();
}
