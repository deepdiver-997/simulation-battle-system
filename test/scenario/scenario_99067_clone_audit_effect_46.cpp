// Effect 46 uses the real 16737 [46:2] to grant two red-damage wards.
// Attribute and ordinary red probes separate usage from cancellation.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 16737;
constexpr int kAttack = 10037;
constexpr int kAgility = 20017;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 100, 2500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 150, 100, 2500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kAttack, kAgility, kAttack, kAttack, kAttack}, 70, 100, 2500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

int remaining(const BattleContext& ctx) {
    int counts = 0;
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id != 46) continue;
        CHECK(counts == 0 && ticket.category == RuleCategory::IMMUNE && ticket.target == kOwner &&
                  ticket.subtype == static_cast<int>(ImmunityType::DAMAGE) && ticket.scope == EffectScope::ON_STAGE &&
                  ticket.remaining_rounds == 0 && !ticket.condition, "46 is one data-only count ticket for red damage");
        counts = ticket.remaining_counts;
    }
    return counts;
}

void cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    check_native(move, 46, {2});
    CHECK(move.id == kMove && move.accuracy == 90 && !move.must_hit, "the real DB attack retains its accuracy");
    check_native(ctx.getPet(kFoe).skills[1], 4, {kSpeed, 100, 2});
    const int pp = move.pp;
    const int hp = ctx.getPet(kFoe).hp();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && ctx.getPet(kFoe).hp() < hp, "the actual carrier hit and spent PP");
    CHECK_EQ(remaining(ctx), 2, "the real cast established two consumable wards");
}

int hp(const BattleContext& ctx) { return ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].hp(); }

void test_ward() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother);
    cast(direct);
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent battle reached the same two-count ward");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(remaining(replay), 2, "46 clone materialized both charges in rule_center_");
    parked.matches(replay, "the decision copied the authoritative count ticket");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(sibling->context());
    CHECK(sibling->context().on_stage[kOwner] == 1 && remaining(sibling->context()) == 0,
          "only the sibling's switch cleared the on-stage ticket");
    parked.matches(ctx, "the mother did not lose the two charges");
    parked.matches(replay, "the replay copy did not lose the two charges");
    const Checkpoint switched(sibling->context());
    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "the fork cannot advance the independent battle");
        parked.matches(ctx, "the original ticket remains parked during follow-up");
        switched.matches(sibling->context(), "the switched state stayed independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same inputs caused identical real pressure outcomes");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw slots agree");
    };
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK_EQ(replay.ability_levels[kFoe][kSpeed], 2, "a real attribute skill was not blocked");
    CHECK_EQ(remaining(replay), 2, "the non-damage action did not spend a charge");
    for (int expected : {1, 0, 0}) {
        const bool blocked = remaining(replay) > 0;
        const int before = hp(replay);
        const auto from = replay.tape_.samples().size();
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill);
        fresh_decision(replay);
        CHECK_EQ(remaining(replay), expected, "each actual blocked hit consumes exactly one charge");
        CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_DAMAGE_IMMUNED && e.actor == kFoe && e.target == kOwner &&
                   e.amount > 0 && e.damage_kind == static_cast<int>(DamageKind::NORMAL);
        }), blocked ? 1 : 0, "damage immunity records the actual blocked red hit");
        CHECK(blocked ? hp(replay) == before : hp(replay) < before, "real HP loss resumes once both copied charges are gone");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ward();
}
