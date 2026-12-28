// Effect 1114: real 33968 [1114:2] zeroes two distinct positive finite PP
// slots only when its attack actually breaks a live 843 from real move 28469.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 33968;
constexpr int kWindow = 28469;
constexpr int kBasic = 10037;
using Pp = std::array<int, 5>;
constexpr Pp kInitialPp{4, 6, 8, 0, -1};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3200);
    auto foe = scenario::make_pet(2, "audit fixture", {kWindow, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3200);
    auto reserve = scenario::make_pet(3, "audit fixture", {kWindow, kBasic, kBasic, kBasic, kBasic}, 90, 100, 3200);
    const auto empty = PetFactory::create_empty_pet();
    for (std::size_t i = 0; i < kInitialPp.size(); ++i) {
        foe.skills[i].pp = kInitialPp[i];
        reserve.skills[i].pp = kInitialPp[i];
    }
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const BattleContext& ctx) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = pet(ctx, kFoe).skills[i].pp;
    return result;
}

bool live_window(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kFoe), [&](const auto& item) {
        const auto& n = item.second;
        return n.getEffectId() == 843 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
               n.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

std::size_t check_zeros(const BattleContext& ctx, const Pp& before, int expected) {
    const auto after = pp(ctx);
    int changed = 0;
    std::size_t zero_slot = before.size();
    for (std::size_t i = 0; i < before.size(); ++i) {
        if (after[i] == before[i]) continue;
        CHECK(after[i] == 0 && before[i] > 0, "1114 can only zero a genuinely positive finite slot");
        ++changed;
        zero_slot = i;
    }
    CHECK_EQ(changed, expected, "1114 zeroed the exact number of distinct eligible slots");
    return zero_slot;
}

struct BeforeAttack {
    Pp foe_pp;
    int owner_pp;
    int foe_hp;
    int epoch;
    std::size_t tape_begin;

    explicit BeforeAttack(const BattleContext& ctx)
        : foe_pp(pp(ctx)), owner_pp(pet(ctx, kOwner).skills[0].pp), foe_hp(pet(ctx, kFoe).hp()),
          epoch(ctx.round_effect_valid_id[kFoe]), tape_begin(ctx.tape_.samples().size()) {}

    void check(const BattleContext& ctx, bool broke) const {
        CHECK(pet(ctx, kFoe).hp() < foe_hp && pet(ctx, kOwner).skills[0].pp == owner_pp - 1,
              "the same unmodified 33968 hit and spent PP");
        const int breaks = count_events(ctx, tape_begin, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
        });
        const int expected = broke ? 1 : 0;
        CHECK(!live_window(ctx) && ctx.round_effect_valid_id[kFoe] == epoch + expected && breaks == expected,
              "only a real 843 break advances the target epoch and emits EVENT_BREAK");
        check_zeros(ctx, foe_pp, 2 * expected);
    }
};

Pp cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1114, {2});
    check_native(pet(ctx, kFoe).skills[0], 843, {4, 2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 85 &&
              move.priority == 3 && move.accuracy == 96 && !move.must_hit,
          "use the original full DB carrier without changing its hit behavior");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(live_window(ctx), "the real 28469 established a live priority window");
    const BeforeAttack before(ctx);
    CHECK((before.foe_pp == Pp{3, 6, 8, 0, -1}), "the opener only spent its own PP; zero and unlimited are ineligible");
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    before.check(ctx, true);
    return before.foe_pp;
}

void test_break_zeros() {
    constexpr unsigned int kSeed = 1235u;
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto undrained = cast(mother);
    CHECK(cast(direct) == undrained, "independent real cast began with the same pre-zero PP");
    const auto& root = mother.context();
    const auto zero_slot = check_zeros(root, undrained, 2);
    CHECK(zero_slot < undrained.size() && undrained[zero_slot] > 0, "the mutation target is a real formerly positive slot");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "straight play reproduced the true break and both random zeroes");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pp(replay)[zero_slot], 0, "1114 clone materialized the actually zeroed finite roster PP slot");
    CHECK(pp(replay) == pp(root), "the two zeroes and every ineligible or untouched slot survived cloning");
    parked.matches(replay, "the clone retained the break epoch, exact PP and RNG cursor");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    auto spent = pp(other);
    const auto positive = std::find_if(spent.begin(), spent.end(), [](int value) { return value > 0; });
    CHECK(positive != spent.end(), "a finite foe slot survived the first two zeroes");
    const auto other_slot = static_cast<int>(positive - spent.begin());
    --*positive;
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill, other_slot);
    fresh_decision(other);
    CHECK(pp(other) == spent, "only the sibling spent PP from the surviving finite slot");
    parked.matches(root, "sibling input did not mutate the source's post-break state");
    parked.matches(replay, "sibling input did not mutate the replay's post-break state");
    const Checkpoint sibling_parked(other);

    const auto both = [&](Action owner, Action foe, int slot = 0) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe, slot);
        fresh_decision(replay);
        control.matches(direct.context(), "fork input did not advance independent straight play");
        parked.matches(root, "continued replay did not mutate the original break and PP state");
        sibling_parked.matches(other, "continued replay did not mutate the sibling's alternate spend");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe, slot);
        fresh_decision(direct.context());
        Checkpoint(direct.context()).matches(replay, "continued play agrees in PP, epochs, HP, RNG, buckets and events");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    };
    CHECK(!live_window(replay) && std::ranges::any_of(pp(replay), [](int value) { return value > 0; }),
          "the negative control still has positive PP to zero but no breakable 843 window");
    const BeforeAttack no_window(replay);
    both(Action::SelectSkill, Action::Skip);
    no_window.check(replay, false);

    both(Action::Skip, Action::ChoosePet, 1);
    CHECK(replay.on_stage[kFoe] == 1 && pp(replay) == kInitialPp, "the reserve started with independent untouched PP");
    check_native(pet(replay, kFoe).skills[0], 843, {4, 2});
    both(Action::Skip, Action::SelectSkill);
    CHECK(live_window(replay), "the reserve actually reopened the real 843 window");
    const BeforeAttack reopened(replay);
    both(Action::SelectSkill, Action::Skip);
    reopened.check(replay, true);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_break_zeros();
}
