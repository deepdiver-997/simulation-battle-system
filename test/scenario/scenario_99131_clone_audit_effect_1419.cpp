// Effect 1419: complete 37201 [1419:1,2] clears genuine boosts on both
// sides, arms a one-use ward and zeroes two different finite PP slots.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 37201, kBoost = 20010, kControl = 36236, kBasic = 10037;
constexpr int kAttack = 0, kFatigue = static_cast<int>(AbnormalStatusId::Fatigue);
using Pp = std::array<int, 5>;
constexpr Pp kInitialPp{4, 0, 5, 8, -1};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBoost, kBasic, kBasic, kBasic}, 200, 100, 4000);
    auto foe = scenario::make_pet(2, "audit fixture", {kBoost, kBasic, kControl, kBasic, kBasic}, 100, 100, 4000);
    auto reserve = scenario::make_pet(3, "audit fixture", {kBoost, kBasic, kControl, kBasic, kBasic}, 80, 100, 4000);
    for (std::size_t i = 0; i < kInitialPp.size(); ++i) {
        foe.skills[i].pp = kInitialPp[i];
        reserve.skills[i].pp = kInitialPp[i];
    }
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const BattleContext& ctx) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = pet(ctx, kFoe).skills[i].pp;
    return result;
}

const RuleTicket* ward(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id == 1419 && !ctx.rule_center_.is_expired(t, ctx.roundCount)) return &t;
    }
    return nullptr;
}

int check_ward(const BattleContext& ctx) {
    const auto* t = ward(ctx);
    CHECK(t, "1419 clone materialized the actual clear-triggered one-use immunity ticket");
    CHECK(t->source_owner == kOwner && t->target == kOwner && t->category == RuleCategory::IMMUNE &&
              t->subtype == static_cast<int>(ImmunityType::ANOMALY) && t->tier == static_cast<int>(ImmunityTier::Modern) &&
              t->scope == EffectScope::ON_STAGE && t->remaining_counts == 1 && t->remaining_rounds == 0 &&
              !t->anomaly_condition && !t->anomaly_roll, "the original grant is a data-only on-stage Modern ward for one application");
    return t->source_id;
}

std::size_t check_zeroes(const BattleContext& ctx, const Pp& before) {
    const auto after = pp(ctx);
    int changed = 0;
    std::size_t zero_slot = before.size();
    for (std::size_t i = 0; i < before.size(); ++i) {
        if (before[i] == after[i]) continue;
        CHECK(before[i] > 0 && after[i] == 0, "only actual positive finite PP can have been zeroed");
        zero_slot = i;
        ++changed;
    }
    CHECK_EQ(changed, 2, "two distinct finite slots are truly zeroed, preserving zero and unlimited sentinels");
    return zero_slot;
}

Pp prepare(Source& battle, bool boosted) {
    const auto& ctx = battle.context();
    const auto& attack = pet(ctx, kOwner).skills[0];
    check_native(attack, 1419, {1, 2});
    check_native(pet(ctx, kOwner).skills[1], 4, {kAttack, 100, 2});
    check_native(pet(ctx, kFoe).skills[0], 4, {kAttack, 100, 2});
    check_native(pet(ctx, kFoe).skills[2], 22, {100, 3});
    CHECK(attack.id == kMove && attack.type == SkillType::Physical && attack.power == 140 && attack.accuracy == 95 &&
              !attack.must_hit && attack.priority == 0, "the actual 37201 carrier retains its natural hit rules and complete clause");
    if (boosted) {
        submit(battle, kOwner, Action::SelectSkill, 1);
        submit(battle, kFoe, Action::SelectSkill, 0);
        fresh_decision(ctx);
        CHECK(ctx.ability_levels[kOwner][kAttack] == 2 && ctx.ability_levels[kFoe][kAttack] == 2,
              "the two genuine Swords Dances established real boosts");
    }
    const auto previous = pp(ctx);
    const int hp = pet(ctx, kFoe).hp();
    const int own_pp = attack.pp;
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && attack.pp == own_pp - 1, "the full original attack landed and paid PP");
    CHECK(ctx.ability_levels[kOwner][kAttack] == 0 && ctx.ability_levels[kFoe][kAttack] == 0,
          "the original positive Attack stages were actually removed from both sides");
    if (boosted) {
        check_zeroes(ctx, previous);
        check_ward(ctx);
    } else CHECK(pp(ctx) == previous && !ward(ctx), "no boost cleared means no PP loss or immunity");
    return previous;
}

void probe(auto& battle, bool guarded) {
    const auto& ctx = battle.context();
    const int hp = pet(ctx, kOwner).hp();
    const int pp_before = pet(ctx, kFoe).skills[2].pp;
    CHECK(pp_before > 0, "the fixed seed leaves the actual Fatigue probe available after the PP zeroes");
    const int round = ctx.roundCount;
    submit(battle, kOwner, Action::Skip);
    submit(battle, kFoe, Action::SelectSkill, 2);
    fresh_decision(ctx);
    CHECK(pet(ctx, kOwner).hp() < hp && pet(ctx, kFoe).skills[2].pp == pp_before - 1,
          "the true Fatigue attack dealt red damage and spent its original finite PP");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kOwner, kFatigue), guarded ? 0 : round + 3,
             "the copied 1419 ward blocks one actual application but not the next");
    CHECK(!ward(ctx), "the attempted genuine status consumed the original ticket when present");
}

void test_clear() {
    Source negative(fixture(), 1235u);
    prepare(negative, false);
    Source mother(fixture(), 1235u);
    Source direct(fixture(), 1235u);
    const auto undrained = prepare(mother, true);
    const auto independent = prepare(direct, true);
    CHECK(independent == undrained, "both authentic clears began from the same real pre-zero PP");
    const auto& root = mother.context();
    const auto zero_slot = check_zeroes(root, undrained);
    CHECK(undrained[zero_slot] > 0, "the MUT target is a genuinely nondefault PP loss");
    const int grant = check_ward(root);
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the independent clear retained exactly the same finite zeroes and live ward");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(check_ward(replay), grant, "the original rule handle remains stable in the clone");
    CHECK_EQ(pp(replay)[zero_slot], 0, "1419 clone materialized the actual selected finite PP zero");
    parked.matches(replay, "both exact PP losses and the live one-use ward survive materialization");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && pp(other) == kInitialPp && check_ward(other) == grant,
          "only the new target kept untouched PP, with its own copy of the caster's ward");
    probe(*sibling, true);
    parked.matches(root, "the alternate target did not consume the parked source's rule");
    parked.matches(replay, "the alternate target did not consume the replay's separate rule");
    const Checkpoint switched(other);
    const auto matched = [&](auto play) {
        const Checkpoint control(direct.context());
        play(*fork);
        control.matches(direct.context(), "cloned continuation cannot advance the independent game");
        parked.matches(root, "cloned continuation did not mutate the original PP or ward");
        switched.matches(other, "the already switched target remains independent");
        play(direct);
        Checkpoint(direct.context()).matches(replay, "real HP, PP, tickets, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    };
    matched([&](auto& battle) {
        const auto& ctx = battle.context();
        const int hp = pet(ctx, kFoe).hp();
        const auto before = pp(ctx);
        submit(battle, kOwner, Action::SelectSkill);
        submit(battle, kFoe, Action::Skip);
        fresh_decision(ctx);
        CHECK(pet(ctx, kFoe).hp() < hp && pp(ctx) == before && check_ward(ctx) == grant,
              "a real repeat with no remaining boosts does not spend additional PP slots or regrant its ward");
    });
    matched([](auto& battle) { probe(battle, true); });
    matched([](auto& battle) { probe(battle, false); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clear();
}
