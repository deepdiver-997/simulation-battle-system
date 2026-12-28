// Effect 583: full 25361 [47,48,583] keeps its two distinct wards and
// zeroes one genuinely positive finite PP slot, never empty/zero or unlimited.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 25361, kBasic = 10037;
using Pp = std::array<int, 5>;
constexpr Pp kStartingPp{5, 7, 9, 0, -1};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 4000);
    auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 4200);
    auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 4300);
    for (std::size_t i = 0; i < kStartingPp.size(); ++i) {
        foe.skills[i].pp = kStartingPp[i];
        reserve.skills[i].pp = kStartingPp[i];
    }
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const ElfPet& p) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = p.skills[i].pp;
    return result;
}

void check_wards(const BattleContext& ctx) {
    bool drop = false, ancient = false;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_owner != kOwner || t.target != kOwner || t.category != RuleCategory::IMMUNE ||
            ctx.rule_center_.is_expired(t, ctx.roundCount)) continue;
        if (t.subtype == static_cast<int>(ImmunityType::STAT_DROP)) drop = true;
        if (t.subtype == static_cast<int>(ImmunityType::ANOMALY) && t.tier == static_cast<int>(ImmunityTier::Ancient)) ancient = true;
    }
    CHECK(drop && ancient, "both genuine co-carrier wards survive and are independent of PP zeroing");
}

std::size_t cast(auto& duel, bool new_target = false) {
    const auto& ctx = duel.context();
    const int slot = new_target ? 1 : ctx.on_stage[kFoe];
    const auto& target = ctx.seerRobot[kFoe].elfPets[slot];
    const auto before = pp(target);
    const int hp = target.hp();
    const int own_pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    submit(duel, kOwner, Action::SelectSkill);
    submit(duel, kFoe, new_target ? Action::ChoosePet : Action::Skip, new_target ? 1 : 0);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == slot && target.hp() == hp && pet(ctx, kOwner).skills[0].pp == own_pp - 1,
          "the authentic attribute cast spent PP on the actual target without dealing damage");
    check_wards(ctx);
    const bool has_pp = std::ranges::any_of(before, [](int value) { return value > 0; });
    const auto after = pp(target);
    std::size_t changed = before.size();
    for (std::size_t i = 0; i < before.size(); ++i) {
        if (after[i] == before[i]) continue;
        CHECK(changed == before.size() && before[i] > 0 && after[i] == 0,
              "there is exactly one genuine zeroing of a formerly positive finite slot when eligible");
        changed = i;
        CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
            return e.type == EventType::EVENT_PP_REDUCED && e.target == kFoe && e.slot == static_cast<int>(i) &&
                   !e.blocked && e.amount == before[i];
        }), 1, "the real PP primitive records the exact selected slot and real debit");
    }
    CHECK_EQ(changed != before.size(), has_pp, "existing zero and unlimited slots are excluded, even with no eligible PP remaining");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_PP_REDUCED && e.target == kFoe;
    }), has_pp ? 1 : 0, "no additional spurious PP decrement events are emitted");
    return changed;
}

std::size_t prepare(Source& duel) {
    const auto& ctx = duel.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.accuracy == 100 && move.must_hit && move.type == SkillType::Attribute && hit.size() == 3,
          "the complete original 25361 carrier retains its full three effects and true guaranteed hit");
    const auto clause = [&](std::size_t index, int id, int arg) {
        const auto& e = hit[index].effect;
        CHECK((e.id == id && e.args.owned_int_args == std::vector{kOwner, kFoe, arg} &&
               !Skills::is_parsed_unit_effect(e) && !e.args.extra && EffectFactory::is_clone_audited(e)),
              "retain the exact authentic native clause for " << id);
    };
    clause(0, 47, 3);
    clause(1, 48, 3);
    clause(2, 583, 1);
    return cast(duel);
}

void test_pp() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto zero_slot = prepare(mother);
    const auto selected = prepare(direct);
    const auto& root = mother.context();
    const Pp undrained = kStartingPp;
    CHECK(zero_slot == selected && zero_slot < undrained.size() && undrained[zero_slot] > 0,
          "the same seed picks the same genuinely positive finite slot in independent live play");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the independent full cast produced identical real PP debits and distinct wards");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pp(pet(replay, kFoe))[zero_slot], 0, "583 clone materialized the actual selected finite PP zero");
    check_wards(replay);
    parked.matches(replay, "clone retains both ward grants and the actual selected PP reduction");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    cast(*sibling, true);
    CHECK(other.on_stage[kFoe] == 1 && pp(other.seerRobot[kFoe].elfPets[0]) == pp(pet(root, kFoe)),
          "only the actual alternate target is subject to a new sampled PP debit");
    parked.matches(root, "the alternate PP debit did not advance the parked source");
    parked.matches(replay, "the alternate PP debit did not advance replay");
    const Checkpoint switched(other);

    for (bool should_change : {true, true, false}) {
        const Checkpoint control(direct.context());
        const auto clone_pick = cast(*fork);
        CHECK_EQ(clone_pick < kStartingPp.size(), should_change, "only genuine remaining eligible PP permits a further debit");
        control.matches(direct.context(), "replay never advances independent control");
        parked.matches(root, "further authentic zeroing does not affect the original nondefault roster PP");
        switched.matches(other, "the switched target and its separate sampled debit stayed independent");
        const auto direct_pick = cast(direct);
        CHECK_EQ(direct_pick, clone_pick, "clone and straight live game sampled the exact same eligible slot");
        Checkpoint(direct.context()).matches(replay, "actual PP, wards, HP, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_pp();
}
