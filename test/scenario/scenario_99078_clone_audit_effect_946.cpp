// Effect 946: complete 24911 [946,47,843] boosts all six stage
// slots twice when current HP is strictly lower, not when it is equal.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 24911;
constexpr int kBasic = 10037;
constexpr int kHeal = 20309;
constexpr int kGrowl = 20002;
constexpr int kMax = 2500;

std::array<SeerRobot, 2> fixture(int missing) {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kHeal, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() -= missing;
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, kMax);
    const auto foe = scenario::make_pet(3, "audit fixture", {kGrowl, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100,
          "the full actual DB carrier 24911 remains unchanged");
    const auto& effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(effects.size(), 3u, "all three DB clauses remain installed");
    const auto check = [&](int i, int id, std::initializer_list<int> args) {
        const auto& e = effects[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) &&
                  !e.args.extra && e.args.owned_int_args.size() == args.size() + 2 &&
                  std::equal(args.begin(), args.end(), e.args.owned_int_args.begin() + 2),
              "the exact DB argument slice is retained for clause " << id);
    };
    check(0, 946, {1});
    check(1, 47, {4});
    check(2, 843, {1, 2});
}

void levels(const BattleContext& ctx, int stage) {
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i], stage, "946 clone materialized the actual lower-HP doubled stages");
    }
}

bool live_priority(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kOwner), [&](const auto& item) {
        const auto& node = item.second;
        return node.getEffectId() == 843 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
               node.valid_id_ == ctx.round_effect_valid_id[kOwner];
    });
}

void cast(Source& source, int missing) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_carrier(move);
    check_native(pet(ctx, kOwner).skills[1], 43, {3});
    check_native(pet(ctx, kFoe).skills[0], 5, {static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK), 100, -1});
    CHECK_EQ(pet(ctx, kFoe).hp() - pet(ctx, kOwner).hp(), missing, "begin at the exact strict comparison boundary");
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the actual multi-clause carrier spent PP");
    levels(ctx, missing > 0 ? 2 : 1);
    CHECK(live_priority(ctx) && ctx.is_immune(kOwner, ImmunityType::STAT_DROP, State::BATTLE_FIRST_SKILL_EFFECT),
          "the original 47 and 843 clauses supplied their live defenses and priority window");
}

void test_lower_hp() {
    Source equal(fixture(0), 1234u);
    cast(equal, 0);
    Source mother(fixture(1), 1234u);
    Source direct(fixture(1), 1234u);
    cast(mother, 1);
    cast(direct, 1);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same-seed direct play reached doubled stages and both companions");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    levels(replay, 2);
    parked.matches(replay, "the branch kept the doubled stages and both live effects");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the alternate branch switched");
    CHECK(other.ability_levels[kOwner][0] == -1 && !live_priority(other),
          "the reserve did not inherit the boosts, priority, or protection from actual Growl");
    parked.matches(root, "only the alternate branch lost its stages and immunity");
    parked.matches(replay, "the replay does not inherit the sibling's drops");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, owner, slot);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        before.matches(direct.context(), "replay did not advance direct play");
        parked.matches(root, "the parked source retained both live companions and its double stages");
        switched.matches(other, "the reserve's independent drop was retained only by the sibling");
        submit(direct, kOwner, owner, slot);
        submit(direct, kFoe, foe);
        Checkpoint(direct.context()).matches(replay, "direct play matches actual HP, PP, stages, timing buckets, timers and RNG");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(Action::SelectSkill, Action::SelectSkill, 1);
    levels(replay, 2);
    CHECK_EQ(pet(replay, kOwner).hp(), pet(replay, kFoe).hp(), "real 20309 brought the owner exactly to equal HP");
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], 1, "the heal at equality is clamped to the actual missing point");
    CHECK_EQ(replay.ws.preemptive_level[kOwner], 2, "while live the original 843 addition applies to the zero-priority heal");
    both(Action::SelectSkill, Action::Skip);
    levels(replay, 3);
    CHECK_EQ(pet(replay, kOwner).hp(), pet(replay, kFoe).hp(), "at equal HP the repeat adds one stage, not two");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_lower_hp();
}
