// Effect 1001: move 25058 retains [1001:1; 48:4; 58:2]. A real
// 12991 cast gives the opponent a live Ancient anomaly before the boost.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 25058;
constexpr int kStatus = 12991;
constexpr int kAttack = 10037;
constexpr int kFrost = static_cast<int>(AbnormalStatusId::Frostbite);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kStatus, kAttack, kAttack, kAttack}, 200, 100, 2400);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 150, 100, 2400);
    const auto foe = scenario::make_pet(3, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 100, 100, 2400);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_levels(const BattleContext& ctx, int expected) {
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i], expected, "the authoritative level follows the live-anomaly test");
        CHECK_EQ(ctx.ws.view_levels[kOwner][i], expected, "the workspace still sees the same level");
        CHECK_EQ(ctx.ability_levels[kFoe][i], 0, "the other side did not receive any boosts");
    }
}

void check_cast(const BattleContext& ctx, std::size_t from, int delta, int prior) {
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(count_events(ctx, from, [=](const BattleEvent& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == i &&
                   e.level_delta == delta && e.level_after == prior + delta;
        }), 1, "the real cast writes one exact change per stat");
    }
    check_levels(ctx, prior + delta);
}

void prepare(Source& source, bool establish_status) {
    auto& ctx = source.context();
    const auto& carrier = ctx.getPet(kOwner).skills[0];
    const auto& effects = carrier.effectBranches().at(SkillExecResult::HIT);
    CHECK(carrier.id == kMove && effects.size() == 3 && effects[0].effect.id == 1001 &&
              effects[1].effect.id == 48 && effects[2].effect.id == 58, "preserve all original companion effects");
    const auto check = [&](int i, int parameter) {
        const auto& e = effects[i].effect;
        CHECK(e.args.owned_int_args.size() == 3 && e.args.owned_int_args[2] == parameter && EffectFactory::is_clone_audited(e),
              "preserve each original parameter and audited function identity");
    };
    check(0, 1);
    check(1, 4);
    check(2, 2);
    check_native(ctx.getPet(kOwner).skills[1], 14, {100});
    submit(source, kOwner, establish_status ? Action::SelectSkill : Action::Skip, establish_status ? 1 : 0);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kFrost), establish_status, "only a real Frostbite cast opens the doubled case");
    const auto from = ctx.tape_.samples().size();
    const int pp = carrier.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(carrier.pp, pp - 1, "the actual three-clause move spent PP");
    check_cast(ctx, from, establish_status ? 2 : 1, 0);
    CHECK(!ctx.rule_center_.entries().empty() && ctx.skills_effects.active_round_count(kOwner) > 0,
          "the real 48 ward and 58 runtime window are also present");
}

void test_boost() {
    Source clear(fixture(), 1234u);
    prepare(clear, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent battle reached the post-boost decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][kAbilityLevelIndexHit], 2,
             "1001 clone materialized the doubled authoritative Accuracy stage");
    parked.matches(replay, "the clone starts with all stages and companions");
    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(sibling->context());
    check_levels(sibling->context(), 0);
    const Checkpoint switched(sibling->context());
    parked.matches(ctx, "switching did not change the mother's levels");
    parked.matches(replay, "switching did not change the other fork's levels");

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "branch input did not move the independent control");
        parked.matches(ctx, "the original decision remains parked");
        switched.matches(sibling->context(), "the switched sibling stays independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed reality agrees on every input");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "hidden timer slots agree");
    };
    CHECK(!replay.has_active_abnormal_status(kFoe, kFrost), "the old Frostbite is inactive at the post-boost decision");
    both(kOwner, Action::SelectSkill, 2);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_levels(replay, 2);
    const auto from = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_cast(replay, from, 1, 2);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_boost();
}
