// Effect 907: real 19601 [907:2] reverses an actual drop then randomly
// zeroes two distinct positive PP slots. Zero and unlimited are ineligible.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 19601;
constexpr int kBasic = 10037;
constexpr int kGrowl = 20002;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
using Pp = std::array<int, 5>;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3200);
    auto foe = scenario::make_pet(2, "audit fixture", {kGrowl, kGrowl, kBasic, kBasic, kBasic}, 100, 100, 3200);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kGrowl, kGrowl, kBasic, kBasic, kBasic}, 90, 100, 3200);
    const auto empty = PetFactory::create_empty_pet();
    constexpr Pp initial{4, 6, 8, 0, -1};
    for (std::size_t i = 0; i < initial.size(); ++i) foe.skills[i].pp = initial[i];
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const BattleContext& ctx) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = pet(ctx, kFoe).skills[i].pp;
    return result;
}

std::size_t check_zeros(const BattleContext& ctx, const Pp& before, int expected) {
    const auto after = pp(ctx);
    int changed = 0;
    std::size_t zero_slot = before.size();
    for (std::size_t i = 0; i < before.size(); ++i) {
        if (after[i] == before[i]) continue;
        CHECK(after[i] == 0 && before[i] > 0, "907 can only zero a genuinely positive finite slot");
        ++changed;
        zero_slot = i;
    }
    CHECK_EQ(changed, expected, "actual reversal success zeroed the exact number of distinct eligible slots");
    return zero_slot;
}

Pp cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 907, {2});
    check_native(pet(ctx, kFoe).skills[0], 5, {kAttack, 100, -1});
    CHECK(move.id == kMove && move.accuracy == 95 && !move.must_hit && move.type == SkillType::Physical,
          "the full real 19601 carrier has its original hit behavior");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], -1, "genuine 20002 put the owner in a dropped state");
    const auto before = pp(ctx);
    const int hp = pet(ctx, kFoe).hp();
    const int use = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && move.pp == use - 1, "the actual carrier attack hit and spent its PP");
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], 1, "the drop really reversed before the PP-zero branch");
    check_zeros(ctx, before, 2);
    return before;
}

void test_zeros() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto undrained = cast(mother);
    CHECK(cast(direct) == undrained, "independent real cast had the same pre-zero eligible values");
    const auto& root = mother.context();
    const auto zero_slot = check_zeros(root, undrained, 2);
    CHECK(zero_slot < undrained.size() && undrained[zero_slot] > 0, "the mutation target is a real formerly positive selected slot");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the exact actual reversal and random PP outcomes");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pp(replay)[zero_slot], 0, "907 clone materialized the actually zeroed finite roster PP slot");
    CHECK(pp(replay) == pp(root), "both random zeroes, untouched slots and unlimited sentinel survive");
    parked.matches(replay, "the branch preserved exact PP, stages and original RNG cursor");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto count = pp(other);
    const auto positive = std::find_if(count.begin(), count.end(), [](int p) { return p > 0; });
    CHECK(positive != count.end(), "one finite foe skill remains available");
    const int other_slot = static_cast<int>(positive - count.begin());
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill, other_slot);
    fresh_decision(other);
    CHECK_EQ(pp(other)[other_slot], count[other_slot] - 1, "only the sibling used the surviving positive PP slot");
    parked.matches(root, "the sibling did not consume source PP or change the reversal outcome");
    parked.matches(replay, "the sibling did not consume replay's PP");
    const Checkpoint sibling_parked(other);
    const auto both = [&](Action owner, Action foe, int target = 0) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe, target);
        fresh_decision(replay);
        control.matches(direct.context(), "fork input did not advance straight play");
        parked.matches(root, "repeat actions did not mutate the original zeroed slots");
        sibling_parked.matches(other, "the sibling's independent spend remains parked");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe, target);
        Checkpoint(direct.context()).matches(replay, "subsequent exact PP, levels, damage, RNG, buckets and events agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    auto before = pp(replay);
    both(Action::SelectSkill, Action::Skip);
    check_zeros(replay, before, 0);
    CHECK_EQ(replay.ability_levels[kOwner][kAttack], 1, "the existing positive stage prevents another zeroing");
    both(Action::Skip, Action::ChoosePet, 1);
    both(Action::Skip, Action::SelectSkill);
    both(Action::Skip, Action::SelectSkill);
    CHECK_EQ(replay.ability_levels[kOwner][kAttack], -1, "the real reserve reestablished a fresh negative stage");
    before = pp(replay);
    both(Action::SelectSkill, Action::Skip);
    CHECK_EQ(replay.ability_levels[kOwner][kAttack], 1, "a new true reversal succeeds");
    check_zeros(replay, before, 2);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_zeros();
}
