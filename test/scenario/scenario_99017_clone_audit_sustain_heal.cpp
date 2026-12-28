// Effect 57: DB move 21173 (sole [57:4,3]). Its two AFTER_ACTION entries
// give one heal per skill irrespective of action order, not one per round.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 57;
constexpr int kMove = 21173;
constexpr int kAgility = 20017;
constexpr int kBasic = 10037;
constexpr int kRounds = 4;
constexpr int kDenom = 3;
constexpr int kMax = 1200;
constexpr int kInitial = 200;
constexpr int kHeal = kMax / kDenom;
constexpr State kTimings[]{State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION};

std::array<SeerRobot, 2> fixture() {
    auto caster = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    caster.hp() = kInitial;
    const auto foe = scenario::make_pet(2, "audit fixture", {kAgility, kBasic, kBasic, kBasic, kBasic}, 120, 100, 3000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_ticks(const BattleContext& ctx, int start, EffectFn cast, bool live, bool removed = false) {
    for (auto state : kTimings) {
        int count = 0;
        for (const auto& [key, node] : ctx.skills_effects.at(state, kOwner)) {
            (void)key;
            if (node.getEffectId() != kEffect || !node.isRoundEffect()) continue;
            CHECK(!removed, "cleanup erased both 57 ticks");
            if (node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
            ++count;
            CHECK(node.owner() == kOwner && node.source_id_ == kEffect && node.getTriggerState() == state &&
                      node.getRegisteredRound() == start && node.getDurationRounds() == kRounds &&
                      node.scope_ == EffectScope::ON_STAGE && !node.once_, "57 preserved the original window metadata");
            const auto& effect = *node.getEffect();
            CHECK((EffectFactory::is_clone_audited(effect) && effect.logic == cast && !effect.args.extra &&
                   effect.args.owned_int_args == std::vector{kOwner, kFoe, kDenom} &&
                   effect.args.owned_vec_offsets == std::vector{0} && effect.args.owned_vec_sizes == std::vector{3}),
                  "57 shares the registered function and owns its three tick operands");
        }
        CHECK_EQ(count, live ? 1 : 0, "the live 57 AFTER_ACTION node survives clone materialization");
    }
}

void check_heal(const BattleContext& ctx, std::size_t from, int amount, int expected_hp) {
    CHECK_EQ(ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].hp(), expected_hp, "57 restored only the expected HP");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], amount, "actual gain is retained in the heal ledger");
    int matches = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type != EventType::EVENT_HEAL_RESTORED || event.target != kOwner) continue;
            CHECK_EQ(event.amount, amount, "the 57 event recorded the same actual gain");
            ++matches;
        }
    }
    CHECK_EQ(matches, amount > 0 ? 1 : 0, "each qualifying action heals once, skip and expiry do not heal");
}

EffectFn setup(Source& source) {
    auto& ctx = source.context();
    auto& skill = ctx.getPet(kOwner).skills[0];
    const int pp = skill.pp;
    const auto cast = check_native(skill, kEffect, {kRounds, kDenom}).logic;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    check_heal(ctx, from, kHeal, kInitial + kHeal);
    CHECK_EQ(skill.pp, pp - 1, "the real carrier spent one PP");
    return cast;
}

void test_window() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    auto& ctx = mother.context();
    const int start = ctx.roundCount;
    const auto cast = setup(mother);
    CHECK(setup(direct) == cast, "same native function in the independent battle");
    check_ticks(ctx, start, cast, true);
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "direct decision after casting the heal window");
    auto fork = mother.clone();
    auto& replay = fork->context();
    check_ticks(replay, start, cast, true);
    parked.matches(replay, "the clone inherited both live heal nodes");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(sibling->context());
    CHECK_EQ(sibling->context().on_stage[kOwner], 1, "only the sibling switched");
    check_ticks(sibling->context(), start, cast, false, true);
    parked.matches(ctx, "switching in the sibling did not clear the mother's window");
    parked.matches(replay, "switching in the sibling did not clear the other fork's window");
    const Checkpoint switched(sibling->context());

    const auto both = [&](int side, Action action, int index = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, index);
        before.matches(direct.context(), "the fork cannot advance direct play");
        parked.matches(ctx, "the mother stayed at the live window decision");
        switched.matches(sibling->context(), "the sibling stayed at its switch decision");
        submit(direct, side, action, index);
        Checkpoint(direct.context()).matches(replay, "same inputs and seed after the window was cloned");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "all anomaly slots agree");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "heal ledgers agree");
    };
    auto from = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    CHECK(replay.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1, "owner acted before the foe's Agility");
    check_heal(replay, from, kHeal, kInitial + 2 * kHeal);

    from = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_heal(replay, from, 0, kInitial + 2 * kHeal);
    check_ticks(replay, start, cast, true);

    from = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill);
    fresh_decision(replay);
    CHECK(replay.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2, "owner now healed in the second action timing");
    check_heal(replay, from, kMax - (kInitial + 2 * kHeal), kMax);
    CHECK_EQ(replay.roundCount, start + kRounds, "the clone reached the original expiry round");
    check_ticks(replay, start, cast, false);

    from = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK(replay.getPet(kOwner).hp() < kMax, "the foe opened a nonzero deficit before the expired heal would have run");
    check_heal(replay, from, 0, replay.getPet(kOwner).hp());
    check_ticks(replay, start, cast, false, true);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
