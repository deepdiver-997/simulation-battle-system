// Effect 945: real 19715 [945] heals to full only on a successful
// round break. The genuine 28469 window supplies the target condition.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 19715;
constexpr int kWindow = 28469;
constexpr int kBasic = 10037;
constexpr int kMax = 2700;
constexpr int kMissing = 1100;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() -= kMissing;
    const auto foe = scenario::make_pet(2, "audit fixture", {kWindow, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool live_window(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kFoe), [&](const auto& item) {
        const auto& n = item.second;
        return n.getEffectId() == 843 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
               n.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

int breaks(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    });
}

int heals(const BattleContext& ctx, std::size_t from, int amount) {
    return count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == amount;
    });
}

int cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 945, {});
    check_native(pet(ctx, kFoe).skills[0], 843, {4, 2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.priority == 3 && move.accuracy == 100 && !move.must_hit,
          "use the original whole DB attack and genuine priority window");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(live_window(ctx), "the opponent's original skill established a live priority window");
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const int hp = pet(ctx, kFoe).hp();
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).hp() < hp, "the actual carrier landed and spent PP");
    CHECK(!live_window(ctx) && ctx.round_effect_valid_id[kFoe] == epoch + 1 && breaks(ctx, from) == 1,
          "the actual attack broke and invalidated the real 843 window");
    CHECK(pet(ctx, kOwner).hp() == kMax && ctx.ws.last_heal_amount[kOwner] == kMissing && heals(ctx, from, kMissing) == 1,
          "the genuine successful break heals to full by the actual missing amount");
    return epoch + 1;
}

void test_heal() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int epoch = cast(mother);
    const int direct_epoch = cast(direct);
    CHECK_EQ(direct_epoch, epoch, "direct run reached the same true break and heal");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the genuine post-break restoration decision is reproducible");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], kMissing, "945 clone materialized the actual successful-break restoration in ws");
    CHECK_EQ(replay.round_effect_valid_id[kFoe], epoch, "the genuine broken round epoch is also retained");
    parked.matches(replay, "the clone retained post-break HP, PP and real heal bookkeeping");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && other.round_effect_valid_id[kFoe] > epoch, "only the switched sibling advances past the break epoch");
    parked.matches(root, "switching the alternate target did not modify the mother's result");
    parked.matches(replay, "switching the alternate target did not modify the replay result");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe, int slot = 0) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe, slot);
        fresh_decision(replay);
        control.matches(direct.context(), "the replay did not advance its independent control");
        parked.matches(root, "a later heal or break cannot alter the parked source");
        switched.matches(other, "the real separate switch outcome stayed independent");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe, slot);
        Checkpoint(direct.context()).matches(replay, "actual HP, healing, PP, stages, epochs, timers, RNG and refreshed effects match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    };
    both(Action::Skip, Action::SelectSkill, 1);
    const int hp = pet(replay, kOwner).hp();
    CHECK(hp < kMax, "a true opposing attack injured the healed owner again");
    auto from = replay.tape_.samples().size();
    both(Action::SelectSkill, Action::Skip);
    CHECK(pet(replay, kOwner).hp() == hp && replay.ws.last_heal_amount[kOwner] == 0 && breaks(replay, from) == 0,
          "an injured owner gets no heal when the same attack finds no live window");
    both(Action::Skip, Action::SelectSkill);
    CHECK(live_window(replay), "the actual target reopened the genuine 843 effect");
    from = replay.tape_.samples().size();
    both(Action::SelectSkill, Action::Skip);
    CHECK(pet(replay, kOwner).hp() == kMax && breaks(replay, from) == 1 && heals(replay, from, kMax - hp) == 1,
          "successful break after replay restores exactly the new actual missing HP");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_heal();
}
