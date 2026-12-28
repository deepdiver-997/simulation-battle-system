// Effect 39: unchanged DB move 10581, sole [39:10,3]. Its real accuracy
// check precedes the separate 10% PP drain roll. The existing handler tests
// the chosen slot after the drain: only that slot reaching zero suppresses
// the action. The suppression resets this round; the roster PP must clone.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Pp = std::array<int, 5>;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 39;
constexpr int kMove = 10581;
constexpr int kBasic = 10037;
constexpr int kChance = 10;
constexpr int kDrop = 3;
constexpr int kMaxHp = 1800;
constexpr int kLowSlot = 0;
constexpr int kHighSlot = 2;
constexpr Pp kStartingPp{3, 2, 9, 12, 0};
constexpr Pp kAfterSuppression{0, 0, 6, 9, 0};
constexpr unsigned kSuccessSeed = 65u; // Accuracy ticket 55, then 39's natural success ticket 9.
constexpr unsigned kFailSeed = 1u;     // Accuracy ticket 7, then 39's natural failure ticket 49.

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kBasic, kBasic, kBasic, kBasic},
                                           200, 80, kMaxHp);
    auto target = scenario::make_pet(2, "audit target", {kBasic, kBasic, kBasic, kBasic, kBasic},
                                     100, 80, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic},
                                            90, 80, kMaxHp);
    for (std::size_t slot = 0; slot < kStartingPp.size(); ++slot) target.skills[slot].pp = kStartingPp[slot];
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({target, reserve, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

Pp pp_of(const ElfPet& pet) {
    Pp pp{};
    for (std::size_t slot = 0; slot < pp.size(); ++slot) pp[slot] = pet.skills[slot].pp;
    return pp;
}

void check_pp(const ElfPet& pet, const Pp& expected) {
    for (std::size_t slot = 0; slot < expected.size(); ++slot) {
        CHECK_EQ(pet.skills[slot].pp, expected[slot], "exact current PP in target skill slot " << slot);
        CHECK_EQ(pet.skills[slot].maxPP, 20, "39 changes current PP, not the DB capacity");
    }
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.power == 120 &&
              skill.accuracy == 100 && !skill.must_hit && skill.priority == 0 && skill.maxPP == 10 && skill.carryEffects.empty(),
          "use unchanged 10581: 100 accuracy, not a synthetic sure-hit attack");
    const auto& raw = skill.rawEffectRecords();
    CHECK((raw.size() == 1 && raw.front().effect_id == kEffect && raw.front().args == std::vector{kChance, kDrop}),
          "the original DB row has the sole [39:10,3] clause");
    const auto& e = check_native(skill, kEffect, {kChance, kDrop});
    CHECK(skill.effectBranches().size() == 1 && e.left_round == 0 &&
              e.logic == EffectFactory::getInstance().getEffect(kEffect).logic &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the real native 39 acts in SKILL_EFFECT, before the attack's red damage");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only ordinary base priority is selected separately");
}

int uses(const BattleContext& ctx, std::size_t from, int side, int skill) {
    return count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == side && e.skill_id == skill;
    });
}

Pp cast_39(Source& battle, int selected, bool expect_drain) {
    auto& ctx = battle.context();
    check_carrier(ctx.getPet(kOwner).skills[0]);
    const Pp before = pp_of(active(ctx, kFoe));
    CHECK(before == kStartingPp && before[selected] > 0, "the selected real skill is legal before the drain");
    const int round = ctx.roundCount;
    const int owner_hp = active(ctx, kOwner).hp();
    const int foe_hp = active(ctx, kFoe).hp();
    const int pp_before = active(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    const auto legacy = sbs_rand_state();
    auto oracle = ctx.rng();
    (void)oracle.next(); // Normal 100%-accuracy check consumes a ticket; it is not the 39 roll.
    CHECK_EQ(oracle.next() % 100 < kChance, expect_drain, "the local seed gives the intended natural 10% outcome");
    (void)oracle.next(); // 10581's normal red variance.
    Pp expected = before;
    if (expect_drain) {
        for (int& pp : expected) if (pp > 0) pp = std::max(0, pp - kDrop);
    }
    const bool blocked = expected[selected] == 0;
    if (!blocked) {
        --expected[selected]; // The foe's actual attack cost, not another drain.
        (void)oracle.next();  // Sure-hit 10037 only consumes red variance.
    }

    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::SelectSkill, selected);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the attack and the selected-action probe completed one round");
    CHECK_EQ(ctx.ws.preemptive_right, PreemptiveRight::SEER_ROBOT_1, "39 executed before the target's selected action");
    CHECK_EQ(uses(ctx, from, kOwner, kMove), 1, "10581 really executed");
    CHECK_EQ(active(ctx, kOwner).skills[0].pp, pp_before - 1, "10581 spent one PP on both outcomes");
    CHECK(active(ctx, kFoe).hp() < foe_hp, "the attack really hit even when the PP roll failed");
    check_pp(active(ctx, kFoe), expected);
    CHECK_EQ(uses(ctx, from, kFoe, kBasic), blocked ? 0 : 1,
             "only depletion of the selected slot suppresses the actual target action");
    CHECK_EQ(ctx.ws.skill_resolution_ready[kFoe], !blocked, "a suppressed action never ran skill resolution");
    CHECK_EQ(active(ctx, kOwner).hp() < owner_hp, !blocked, "only the actual unsuppressed counterattack can damage the caster");
    CHECK(!ctx.has_any_active_abnormal_status(kFoe) && !ctx.cannot_act_round[kFoe],
          "39 is not an anomaly and the action suppression flag clears at round completion");
    CHECK(ctx.rng().state() == oracle.state() && ctx.rng().draw_count() == oracle.draw_count(),
          "actual hit, native PP roll and eligible attack variance draws are distinct and local");
    CHECK_EQ(sbs_rand_state(), legacy, "the compatibility RNG was not used");
    return expected;
}

void test_selected_pp_loss() {
    Source failed(fixture(), kFailSeed);
    const Pp missed_drain = cast_39(failed, kLowSlot, false);
    CHECK((missed_drain == Pp{2, 2, 9, 12, 0}), "failed 39 roll leaves only ordinary selected-slot PP consumption");
    Source other_slot(fixture(), kSuccessSeed);
    const Pp not_blocked = cast_39(other_slot, kHighSlot, true);
    CHECK((not_blocked == Pp{0, 0, 5, 9, 0}),
          "zeroing an unselected slot does not stop a selected slot with PP remaining");

    Source mother(fixture(), kSuccessSeed);
    Source direct(fixture(), kSuccessSeed);
    const auto& root = mother.context();
    const Pp undrained = pp_of(active(root, kFoe));
    CHECK(undrained == kStartingPp, "capture the actual pre-drain roster for the clone-only MUT");
    CHECK(cast_39(mother, kLowSlot, true) == kAfterSuppression, "successful 39 zeroed the selected three-PP slot");
    CHECK(cast_39(direct, kLowSlot, true) == kAfterSuppression, "independent same-seed play produced the same PP and suppression");
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct FSM reached the same PP-drained decision");

    auto fork = mother.clone();
    auto& replay = fork->context();
    CHECK(pp_of(active(root, kFoe)) == kAfterSuppression, "the source's original drained roster remains intact");
    CHECK_EQ(active(replay, kFoe).skills[kLowSlot].pp, kAfterSuppression[kLowSlot],
             "39 clone retained the exact drained selected-slot PP in roster");
    check_pp(active(replay, kFoe), kAfterSuppression);
    parked.matches(replay, "the fork retained the post-drain roster decision");

    auto sibling = mother.clone();
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    submit(*sibling, kOwner, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kFoe], 1, "only the sibling replaced the drained target");
    check_pp(active(swapped, kFoe), Pp{20, 20, 20, 20, 20});
    check_pp(swapped.seerRobot[kFoe].elfPets[0], kAfterSuppression);
    parked.matches(root, "sibling switching did not alter the mother's roster");
    parked.matches(replay, "sibling switching did not alter the replay roster");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input cannot advance direct play");
        parked.matches(root, "fork input cannot change the parked source");
        check_pp(active(root, kFoe), kAfterSuppression);
        switched.matches(swapped, "fork input cannot change the switched sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed independent FSM matches after each input");
        check_pp(active(replay, kFoe), pp_of(active(direct.context(), kFoe)));
    };
    auto expected = kAfterSuppression;
    for (int slot : {kHighSlot, kHighSlot + 1}) {
        const int hp = active(replay, kOwner).hp();
        const auto from = replay.tape_.samples().size();
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill, slot);
        fresh_decision(replay);
        fresh_decision(direct.context());
        --expected[slot];
        check_pp(active(replay, kFoe), expected);
        CHECK_EQ(uses(replay, from, kFoe, kBasic), 1, "the target resumes using a still-positive PP slot next round");
        CHECK(active(replay, kOwner).hp() < hp, "the recovered action really landed red damage");
    }
    CHECK_EQ(replay.roundCount, start + 2, "two full post-fork replay rounds completed");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_selected_pp_loss();
}
