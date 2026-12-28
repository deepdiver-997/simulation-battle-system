// Effect 794: real 19016 [794:2] grants a duration-based red ward
// only when it actually removes an opposing positive stat stage.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 19016;
constexpr int kBasic = 10037;
constexpr int kBoost = 20010;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 2700);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 170, 100, 2700);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBoost, kBasic, kBasic, kBasic, kBasic}, 100, 100, 2700);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const RuleTicket* rule(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) if (t.source_effect_id == 794) return &t;
    return nullptr;
}

void check_ward(const BattleContext& ctx, int start) {
    const auto* ticket = rule(ctx);
    CHECK(ticket, "794 clone materialized the successful-clear red ward in rule_center_");
    CHECK(ticket->category == RuleCategory::IMMUNE && ticket->target == kOwner && ticket->scope == EffectScope::ON_STAGE &&
              ticket->subtype == static_cast<int>(ImmunityType::DAMAGE) && ticket->remaining_counts == 0 &&
              ticket->register_round == start && ticket->remaining_rounds == 2 && !ticket->condition &&
              !ticket->anomaly_condition && !ticket->anomaly_roll,
          "the real two-round immunity is pure data and not a consumable hit charge");
    CHECK(ctx.is_immune(kOwner, ImmunityType::DAMAGE, State::BATTLE_FIRST_ATTACK_DAMAGE), "the cloned duration ticket is actually active");
}

int cast(Source& source, bool boosted) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 794, {2});
    check_native(pet(ctx, kFoe).skills[0], 4, {kAttack, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.priority == 3 && move.accuracy == 100 && !move.must_hit,
          "the complete 19016 DB move retains its real accuracy and priority");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, boosted ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kAttack], boosted ? 2 : 0, "only an actual opposing boost supplies a stage to clear");
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    const int start = ctx.roundCount;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && move.pp == pp - 1, "the genuine carrier hit and spent one PP");
    CHECK_EQ(ctx.ability_levels[kFoe][kAttack], 0, "the actual positive stage, when present, was cleared");
    if (boosted) check_ward(ctx, start);
    else CHECK(!rule(ctx), "the same attack against an empty stage view grants no ward");
    return start;
}

void test_ward() {
    Source no_boost(fixture(), 1234u);
    cast(no_boost, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int start = cast(mother, true);
    const int direct_start = cast(direct, true);
    CHECK_EQ(direct_start, start, "the same real clear created the same duration ticket in direct play");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the genuine clear and protection reached the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ward(replay, start);
    parked.matches(replay, "the fork retains the nondefault red protection");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && pet(other, kOwner).hp() < 2700,
          "the reserve in the alternate branch did not inherit the original ward");
    parked.matches(root, "the reserve's real hit did not clear the source rule");
    parked.matches(replay, "the reserve's real hit did not clear the replay rule");
    const Checkpoint switched(other);

    for (bool blocked : {true, false}) {
        const int hp = pet(replay, kOwner).hp();
        const auto from = replay.tape_.samples().size();
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        control.matches(direct.context(), "the branch did not advance straight play");
        parked.matches(root, "expiry and continued damage did not advance the original rule");
        switched.matches(other, "the alternate switched state stayed parked");
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, Action::SelectSkill, 1);
        Checkpoint(direct.context()).matches(replay, "actual immune and open red attacks match HP, PP, RNG, timers and buckets");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_DAMAGE_IMMUNED && e.actor == kFoe && e.target == kOwner &&
                   e.amount > 0 && e.damage_kind == static_cast<int>(DamageKind::NORMAL);
        }), blocked ? 1 : 0, "only the first actual source red hit meets the timed ward");
        CHECK(blocked ? pet(replay, kOwner).hp() == hp : pet(replay, kOwner).hp() < hp,
              "the actual red HP loss returns normally after the copied duration ends");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ward();
}
