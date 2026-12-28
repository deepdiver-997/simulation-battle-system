// Effect 1283: real 25896 [1283,532,843] awards double stages when
// its caster moves first and single stages when a genuine faster move wins.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 25896;
constexpr int kBasic = 10037;
constexpr int kQuick = 10630;
constexpr int kMax = 3000;
constexpr int kMissing = 600;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() -= kMissing;
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 170, 100, kMax);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kQuick, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void levels(const BattleContext& ctx, int expected) {
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i], expected, "1283 clone materialized the actual first-move doubled stages");
    }
}

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.priority == 0,
          "the unchanged full DB move has zero inherent priority");
    const auto& effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(effects.size(), 3u, "1283, 532 and 843 all execute in the real fixture");
    const auto check = [&](int i, int id, std::initializer_list<int> args) {
        const auto& e = effects[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) &&
                  !e.args.extra && e.args.owned_int_args.size() == args.size() + 2 &&
                  std::equal(args.begin(), args.end(), e.args.owned_int_args.begin() + 2),
              "the exact DB argument slice is retained for clause " << id);
    };
    check(0, 1283, {1});
    check(1, 532, {4, 3});
    check(2, 843, {2, 2});
    CHECK(pet(ctx, kFoe).skills[1].id == kQuick && pet(ctx, kFoe).skills[1].priority == 3 &&
              pet(ctx, kFoe).skills[1].effectBranches().empty(), "the genuine +3 opposing attack has no extra effects");
}

void first(Source& source) {
    auto& ctx = source.context();
    check_carrier(ctx);
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1 && pet(ctx, kOwner).skills[0].pp == pp - 1,
          "real speed order let the owner cast before an actual opposing move");
    levels(ctx, 2);
    CHECK_EQ(pet(ctx, kFoe).hp(), kMax - kMissing, "the real 532 companion landed equal-heal pink damage before the foe could act");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.amount == kMissing && e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE);
    }), 1, "the full carrier also issued the original equal-restore segment");
}

void test_first_move() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    first(mother);
    first(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent play reached the same first-move boost decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    levels(replay, 2);
    parked.matches(replay, "the branch retains the doubled stages and both real companions");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the alternate branch switched to its reserve");
    levels(other, 0);
    parked.matches(root, "the switch did not clear the mother's stages");
    parked.matches(replay, "the switch did not clear the replay's stages");
    const Checkpoint sibling_parked(other);
    const auto both = [&](int owner_index, int foe_index) {
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, owner_index);
        submit(*fork, kFoe, Action::SelectSkill, foe_index);
        fresh_decision(replay);
        before.matches(direct.context(), "the replay cannot advance the control");
        parked.matches(root, "different speed and priority inputs do not alter the source");
        sibling_parked.matches(other, "the switched branch retains its own stages");
        submit(direct, kOwner, Action::SelectSkill, owner_index);
        submit(direct, kFoe, Action::SelectSkill, foe_index);
        Checkpoint(direct.context()).matches(replay, "direct replay agrees on actual HP, stages, order, PP, buckets, RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers match");
    };
    both(0, 1);
    CHECK(replay.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2 && replay.ws.preemptive_level[kOwner] == 2 &&
              replay.ws.preemptive_level[kFoe] == 3,
          "843 is still active, but the genuine +3 move makes the repeat carrier act second");
    levels(replay, 3);
    both(1, 0);
    levels(replay, 3);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_first_move();
}
