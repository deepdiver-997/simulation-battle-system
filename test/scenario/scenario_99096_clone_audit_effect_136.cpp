// Effect 136: real 12548 [136:4] heals on the existing SKILL_INVALID
// branch. The opposing real 20498 [52:2] supplies a genuine invalid use.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 12548;
constexpr int kSeal = 20498;
constexpr int kBasic = 10037;
constexpr int kMax = 2400;
constexpr int kHeal = kMax / 4;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    owner.hp() = 800;
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kMax);
    const auto foe = scenario::make_pet(3, "audit fixture", {kSeal, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Special && move.accuracy == 85 && !move.must_hit,
          "use the entire actual DB carrier without forcing a miss or changing accuracy");
    const auto& branches = move.effectBranches();
    CHECK(branches.size() == 1 && branches.contains(SkillExecResult::SKILL_INVALID), "the only original clause is on invalid use");
    const auto& effects = branches.at(SkillExecResult::SKILL_INVALID);
    CHECK_EQ(effects.size(), 1u, "the real invalid branch contains only [136:4]");
    const auto& e = effects.front().effect;
    CHECK((e.id == 136 && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
           e.args.owned_int_args.size() == 3 && e.args.owned_int_args[2] == 4), "the exact native invalid-use branch is retained");
    check_native(pet(ctx, kFoe).skills[0], 52, {2});
}

void cast(Source& source) {
    auto& ctx = source.context();
    carrier(ctx);
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    const int hp = pet(ctx, kOwner).hp();
    const int foe_hp = pet(ctx, kFoe).hp();
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill, 1);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2 && pet(ctx, kOwner).skills[0].pp == pp - 1,
          "a genuine faster opponent attack triggered the original seal and the invalid attempt still spent PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kFoe && e.target == kOwner && e.amount == 52 && e.blocked;
    }), 1, "actual 52 blocked the original attack rather than relying on a fixture miss");
    CHECK_EQ(pet(ctx, kFoe).hp(), foe_hp, "the sealed carrier did not deal red damage");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], kHeal, "the actual invalid-use branch produces a nonzero quarter heal");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == kHeal;
    }), 1, "one measured invalid-use result was restored");
    CHECK(pet(ctx, kOwner).hp() < hp + kHeal, "the real opponent hit first and remains reflected in the authoritative HP");
}

void test_invalid_heal() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother);
    cast(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the same seed and real seal produced an identical restoration");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], kHeal, "136 clone materialized the actual invalid-use heal in ws");
    parked.matches(replay, "post-invalid HP, PP and heal ledger survived materialization");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && pet(other, kOwner).hp() == kMax, "only the sibling uses its full-HP reserve");
    parked.matches(root, "the switched sibling did not change the original healed pet");
    parked.matches(replay, "the switched sibling did not change the replay");
    const Checkpoint switched(other);
    bool landed = false;
    for (int i = 0; i < 2; ++i) {
        const int hp = pet(replay, kOwner).hp();
        const int foe_hp = pet(replay, kFoe).hp();
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill);
        submit(*fork, kFoe, Action::Skip);
        fresh_decision(replay);
        control.matches(direct.context(), "replay inputs did not advance its control");
        parked.matches(root, "the original invalid-use heal and HP remain parked");
        switched.matches(other, "the chosen reserve stayed isolated");
        submit(direct, kOwner, Action::SelectSkill);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "real post-seal hits, misses, red, healing, PP and RNG match straight play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        if (pet(replay, kFoe).hp() < foe_hp) {
            CHECK(pet(replay, kOwner).hp() == hp && replay.ws.last_heal_amount[kOwner] == 0,
                  "an authentic landed cast after expiration does not run the invalid-use heal");
            landed = true;
        }
    }
    CHECK(landed, "at least one real unsealed hit provides the positive-control attack");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_invalid_heal();
}
