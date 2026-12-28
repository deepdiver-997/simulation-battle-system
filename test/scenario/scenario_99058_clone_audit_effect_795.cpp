// Effect 795: real 18335 [180,795]/[20,80] retains its round break.
// Each use increases red damage, capped at 80%. A value-only TEAM watcher
// clears the per-side count on that side's next actual entry, not the foe's.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 18335;
constexpr int kWindow = 28469;
constexpr int kBasic = 10037;
constexpr int kCount = 990179510 + kOwner;
constexpr int kArmed = 990179520 + kOwner;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 10000);
    const auto owner_reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 120, 100, 10000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kWindow, kBasic, kBasic, kBasic, kBasic}, 90, 100, 10000);
    const auto foe_reserve = scenario::make_pet(4, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 70, 100, 10000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, owner_reserve, empty, empty, empty, empty}),
            SeerRobot({foe, foe_reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.power == 160 && move.must_hit && move.type == SkillType::Special && move.maxPP == 5,
          "the full 18335 DB carrier retains power, PP and its original hit rule");
    const auto& effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(effects.size(), 2u, "both real DB clauses are installed");
    for (const auto& entry : effects) {
        const auto& e = entry.effect;
        CHECK(EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra,
              "both clauses are owned, admitted native effects");
        CHECK((e.id == 180 && e.args.owned_int_args.size() == 2) ||
                  (e.id == 795 && e.args.owned_int_args.size() == 4 &&
                   e.args.owned_int_args[2] == 20 && e.args.owned_int_args[3] == 80),
              "the original [180,795]/[20,80] payload is unchanged");
    }
    CHECK(effects[0].effect.id != effects[1].effect.id, "both 180 and 795 are really present");
}

void check_watcher(const BattleContext& ctx, int start) {
    const auto& watchers = ctx.event_center_.watchers();
    CHECK_EQ(watchers.size(), 1u, "795 clone materialized the live enter-stage watcher in event_center_");
    const auto& w = watchers.begin()->second;
    CHECK(w.type == EventType::EVENT_ENTER_STAGE && w.owner == kOwner && w.scope_ == WatcherScope::TEAM &&
              w.register_round == start && w.duration_rounds == 0 && !w.once && w.valid_id_ == 0 &&
              w.source_effect_id == 0 && w.clone_copyable && w.fn && *w.fn,
          "one audited, permanent value callback retains the original metadata");
    CHECK(battle_int_slot(ctx, kArmed) == 1, "the typed arm flag is set exactly once");
}

void check_hit(const BattleContext& ctx, int expected_uses, int hp_before, int pp_before, std::size_t from) {
    CHECK(battle_int_slot(ctx, kCount) == expected_uses, "795 advances the authoritative typed use counter");
    CHECK_EQ(ctx.resolvedDamage.addPct, std::min(20 * expected_uses, 80), "each use applies the real capped AMP");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp_before - 1, "the actual carrier spent one PP");
    const auto loss = hp_before - pet(ctx, kFoe).hp();
    CHECK(loss > 0, "real amplified damage reached the active foe");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.amount == loss && e.damage_kind == static_cast<int>(DamageKind::NORMAL);
    }), 1, "authoritative HP loss agrees with a single real red event");
}

int prepare(Source& source) {
    auto& ctx = source.context();
    check_carrier(pet(ctx, kOwner).skills[0]);
    check_native(pet(ctx, kFoe).skills[0], 843, {4, 2});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    const int target_epoch = ctx.round_effect_valid_id[kFoe];
    const int start = ctx.roundCount;
    const int hp = pet(ctx, kFoe).hp();
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    check_hit(ctx, 1, hp, pp, from);
    check_watcher(ctx, start);
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], target_epoch + 1, "the unmodified 180 clause also broke the live 843 window");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    }), 1, "the true sibling clause emitted exactly one break of the target's active window");
    return start;
}

void test_ramp() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int start = prepare(mother);
    CHECK_EQ(prepare(direct), start, "direct play built the same first stack and watcher");
    const auto& root = mother.context();
    const StoredCheckpoint parked(root);
    parked.matches(direct.context(), "same-seed direct play reached the same stacked decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_watcher(replay, start);
    CHECK(battle_int_slot(replay, kCount) == 1, "the cloned typed counter starts at the real first use");
    parked.matches(replay, "the clone retains first stack, both clauses, and all replay state");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    for (int uses : {2, 3, 4, 5}) {
        const int hp = pet(other, kFoe).hp();
        const int pp = pet(other, kOwner).skills[0].pp;
        const auto from = other.tape_.samples().size();
        submit(*sibling, kOwner, Action::SelectSkill);
        submit(*sibling, kFoe, Action::Skip);
        fresh_decision(other);
        check_hit(other, uses, hp, pp, from);
        check_watcher(other, start);
        parked.matches(root, "only the sibling's uninterrupted ramp increased");
        parked.matches(replay, "the replay retained its independent first stack");
    }
    const StoredCheckpoint sibling_parked(other);
    const auto both = [&](int side, Action action, int index = 0) {
        const StoredCheckpoint before(direct.context());
        submit(*fork, side, action, index);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(root, "switch and entry in a branch did not clear the source stack");
        check_watcher(root, start);
        sibling_parked.matches(other, "the capped sibling stayed independent");
        submit(direct, side, action, index);
        StoredCheckpoint(direct.context()).matches(replay, "direct play agrees on RNG, PP, HP, buckets and both typed keys");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(kOwner, Action::Skip);
    both(kFoe, Action::ChoosePet, 1);
    fresh_decision(replay);
    CHECK(replay.on_stage[kFoe] == 1 && battle_int_slot(replay, kCount) == 1,
          "a genuine opposing enter-stage event cannot erase the owner's count");
    both(kOwner, Action::ChoosePet, 1);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK(replay.on_stage[kOwner] == 1 && !replay.plugin_storage.contains(kCount),
          "the copied callback erased the counted stack on the owner's next actual entry");
    check_watcher(replay, start);
    both(kOwner, Action::ChoosePet, 0);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK(replay.on_stage[kOwner] == 0 && !replay.plugin_storage.contains(kCount),
          "the original carrier returned without its old stack");
    for (int uses : {1, 2}) {
        const int hp = pet(replay, kFoe).hp();
        const int pp = pet(replay, kOwner).skills[0].pp;
        const auto from = replay.tape_.samples().size();
        both(kOwner, Action::SelectSkill);
        both(kFoe, Action::Skip);
        fresh_decision(replay);
        check_hit(replay, uses, hp, pp, from);
        check_watcher(replay, start);
        check_watcher(direct.context(), start);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ramp();
}
