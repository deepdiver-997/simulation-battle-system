// Effect 1874: real 37235 [1874] mirrors a genuine Attack drop only
// in the damage view, then restores it before the next decision. The
// per-slot saved level and rewrite audit mask are independent typed data.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 37235;
constexpr int kBasic = 10037;
constexpr int kBoost = 20117;
constexpr int kGrowl = 20002;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSaved = 991874000 + kOwner * 8 + kAttack;
constexpr int kMask = 991874100 + kOwner;
constexpr int kAudit = 991874200 + kOwner;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBoost, kBasic, kBasic}, 200, 100, 2500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 170, 100, 2500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kGrowl, kBasic, kBasic, kBasic, kBasic}, 100, 100, 2500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_rewrite(const BattleContext& ctx, int level) {
    CHECK(battle_int_slot(ctx, kSaved) == level && battle_int_slot(ctx, kAudit) == (1 << kAttack),
          "1874 clone materialized the actual saved negative level and rewrite audit in plugin_storage");
    CHECK(battle_int_slot(ctx, kMask) == 0, "the real AFTER_ACTION restore cleared the pending mask");
    CHECK(ctx.ability_levels[kOwner][kAttack] == level && ctx.ws.view_levels[kOwner][kAttack] == level,
          "the real stage never changed and the temporary positive view already restored");
}

int cast(Source& source, bool positive) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1874, {});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.accuracy == 95 && !move.must_hit,
          "37235 remains the full original one-clause physical attack");
    check_native(pet(ctx, kOwner).skills[2], 4, {kAttack, 100, 1});
    check_native(pet(ctx, kFoe).skills[0], 5, {kAttack, 100, -1});
    submit(source, kOwner, positive ? Action::SelectSkill : Action::Skip, 2);
    submit(source, kFoe, positive ? Action::Skip : Action::SelectSkill);
    fresh_decision(ctx);
    const int initial = positive ? 1 : -1;
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], initial, "genuine skill actions supplied the authoritative comparison stage");
    const int hp = pet(ctx, kFoe).hp();
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    const int amount = hp - pet(ctx, kFoe).hp();
    CHECK(amount > 0 && move.pp == pp - 1, "the actual 37235 did real red damage and spent PP");
    if (!positive) check_rewrite(ctx, initial);
    else CHECK(battle_int_slot(ctx, kAudit) == 0 && !battle_int_slot(ctx, kSaved),
               "the real positive control needed no temporary rewrite");
    return amount;
}

void test_attack_view() {
    Source positive(fixture(), 1234u);
    const int boosted = cast(positive, true);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int mirrored = cast(mother, false);
    const int direct_mirrored = cast(direct, false);
    CHECK(mirrored * 10 >= boosted * 9 && mirrored * 10 <= boosted * 11,
          "real mirrored red damage is in the boosted range despite different setup rolls");
    CHECK_EQ(direct_mirrored, mirrored, "the independent same-input battle mirrored actual damage identically");
    const auto& root = mother.context();
    const StoredCheckpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same saved negative level and restored view");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_rewrite(replay, -1);
    parked.matches(replay, "both typed history and restored view survive the fork");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][kAttack] == 0,
          "the switched pet has no drop while the other fork keeps its genuine negative stage");
    parked.matches(root, "the sibling's switch did not erase the mother state");
    parked.matches(replay, "the sibling's switch did not erase replay's state");
    const StoredCheckpoint switched(other);
    const auto both = [&](Action owner, Action foe, int slot = 0) {
        const StoredCheckpoint before(direct.context());
        submit(*fork, kOwner, owner, slot);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        before.matches(direct.context(), "fork inputs never advance the same-seed control");
        parked.matches(root, "the original negative stage and exact typed audit remain parked");
        switched.matches(other, "the alternative sibling remains independent");
        submit(direct, kOwner, owner, slot);
        submit(direct, kFoe, foe);
        StoredCheckpoint(direct.context()).matches(replay, "direct play agrees on exact storage, view, HP, PP, RNG, buckets and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    const int pos_before = pet(positive.context(), kFoe).hp();
    submit(positive, kOwner, Action::SelectSkill, 1);
    submit(positive, kFoe, Action::Skip);
    const int before = pet(replay, kFoe).hp();
    both(Action::SelectSkill, Action::Skip, 1);
    const int weaker = before - pet(replay, kFoe).hp();
    CHECK(weaker > 0 && weaker < pos_before - pet(positive.context(), kFoe).hp(),
          "the next normal real attack has true negative strength rather than the previous positive view");
    both(Action::Skip, Action::SelectSkill);
    CHECK_EQ(replay.ability_levels[kOwner][kAttack], -2, "the real foe can still add a second drop");
    both(Action::SelectSkill, Action::Skip);
    check_rewrite(replay, -2);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_attack_view();
}
