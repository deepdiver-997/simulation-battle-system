// Effect 1187: real 37327 [1187:100,1] attempts Poison and falls back
// to breaking genuine round effects only when the anomaly does not land.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 37327;
constexpr int kBasic = 10037;
constexpr int kWard = 28169;
constexpr int kPriority = 28469;
constexpr int kPoison = static_cast<int>(AbnormalStatusId::Poison);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kWard, kPriority, kBasic, kBasic, kBasic}, 100, 100, 3500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool live_priority(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kFoe), [&](const auto& item) {
        const auto& node = item.second;
        return node.getEffectId() == 843 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
               node.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

int breaks(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    });
}

int cast(Source& source, bool ward) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1187, {100, kPoison});
    CHECK(move.id == kMove && move.accuracy == 95 && !move.must_hit, "the real 37327 kept its exact effect and accuracy");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill, ward ? 0 : 1);
    fresh_decision(ctx);
    CHECK(live_priority(ctx), "the genuine opposing source move created an active 843 window");
    CHECK_EQ(ctx.is_immune(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kPoison), ward,
             "only the full 28169 opened a one-use Modern ward in addition to the priority window");
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const int hp = pet(ctx, kFoe).hp();
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && move.pp == pp - 1, "the actual 37327 hit and spent PP");
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kPoison), !ward, "the poisoning attempt failed only when it consumed the real ward");
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch + (ward ? 1 : 0), "only failed Poison breaks the priority window");
    CHECK_EQ(live_priority(ctx), !ward, "successful Poison does not remove an actual live 843 window");
    CHECK_EQ(breaks(ctx, from), ward ? 1 : 0, "one matching break occurs only on the failed Poison branch");
    return epoch + (ward ? 1 : 0);
}

void test_fallback() {
    Source no_ward(fixture(), 1234u);
    cast(no_ward, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int epoch = cast(mother, true);
    CHECK_EQ(cast(direct, true), epoch, "same-seed direct play reached a genuinely broken priority epoch");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same failed-Poison fallback decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.round_effect_valid_id[kFoe], epoch, "1187 clone materialized the actual fallback break epoch");
    parked.matches(replay, "the branch preserves the consumed ward and the broken epoch");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && other.round_effect_valid_id[kFoe] > epoch,
          "only the alternate switch branch advances the foe epoch again");
    parked.matches(root, "the source retained its exact fallback epoch");
    parked.matches(replay, "the replay did not inherit the switch epoch");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe, int foe_slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe, foe_slot);
        fresh_decision(replay);
        before.matches(direct.context(), "the replay cannot advance the direct control");
        parked.matches(root, "the original failed-Poison decision stayed parked");
        switched.matches(other, "the sibling's switch stayed independent");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe, foe_slot);
        Checkpoint(direct.context()).matches(replay, "same-seed real move order, damage, timers, buckets and RNG agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(Action::Skip, Action::SelectSkill, 1);
    CHECK(live_priority(replay), "the foe opened a new priority window without a Modern ward");
    const auto from = replay.tape_.samples().size();
    both(Action::SelectSkill, Action::Skip);
    CHECK(replay.has_active_abnormal_status(kFoe, kPoison) && live_priority(replay),
          "successful Poison on the later actual cast preserves the newly opened window");
    CHECK_EQ(breaks(replay, from), 0, "success has no fallback break event");
    CHECK_EQ(replay.round_effect_valid_id[kFoe], epoch, "there was no additional break epoch after a successful application");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_fallback();
}
