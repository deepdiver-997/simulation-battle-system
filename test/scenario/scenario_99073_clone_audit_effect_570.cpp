// Effect 570: real 15648 [570:1] registers one ON_STAGE red-damage
// immunity charge. The charge belongs only to the battle branch that uses it.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 15648;
constexpr int kBasic = 10037;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 2500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 140, 100, 2500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 2500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int charge(const BattleContext& ctx) {
    int count = 0;
    for (const auto& entry : ctx.rule_center_.entries()) {
        if (entry.source_effect_id != 570) continue;
        CHECK(count == 0 && entry.category == RuleCategory::IMMUNE && entry.target == kOwner &&
                  entry.subtype == static_cast<int>(ImmunityType::DAMAGE) && entry.scope == EffectScope::ON_STAGE &&
                  entry.remaining_rounds == 0 && !entry.condition,
              "the original 570 rule is one pure data charge with no duration or callback");
        count = entry.remaining_counts;
    }
    return count;
}

void cast(Source& source) {
    auto& ctx = source.context();
    const auto& skill = pet(ctx, kOwner).skills[0];
    check_native(skill, 570, {1});
    CHECK(skill.id == kMove && skill.must_hit && skill.power == 150 && skill.type == SkillType::Physical,
          "the original full 15648 carrier remains a real attack");
    const int hp = pet(ctx, kFoe).hp();
    const int pp = skill.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && skill.pp == pp - 1, "the real attack landed and spent PP");
    CHECK_EQ(charge(ctx), 1, "the actual hit registered an unconsumed one-use ward");
}

void check_pressure(const BattleContext& ctx, int hp, int pp, std::size_t from, bool blocked) {
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, pp - 1, "the foe spent PP whether or not its damage was blocked");
    CHECK(blocked ? pet(ctx, kOwner).hp() == hp : pet(ctx, kOwner).hp() < hp,
          "the charge prevents only real red HP loss then ordinary damage resumes");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_DAMAGE_IMMUNED && e.actor == kFoe && e.target == kOwner && e.amount > 0 &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL);
    }), blocked ? 1 : 0, "the actual red-damage immunity event distinguishes using a charge from a miss");
    CHECK_EQ(charge(ctx), 0, "no charge remains after this pressure");
}

void test_ward() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother);
    cast(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same unconsumed data ticket");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(charge(replay), 1, "570 clone materialized the remaining red-only charge in rule_center_");
    parked.matches(replay, "the fork preserved the unconsumed ward");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int hp = other.seerRobot[kOwner].elfPets[1].hp();
    const int pp = pet(other, kFoe).skills[0].pp;
    const auto from = other.tape_.samples().size();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the sibling switched and cleared its ward");
    check_pressure(other, hp, pp, from, false);
    parked.matches(root, "sibling did not consume the parked source's charge");
    parked.matches(replay, "sibling did not consume the replay's charge");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe) {
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        before.matches(direct.context(), "fork replay did not advance the same-seed control");
        parked.matches(root, "the original charge remained parked");
        switched.matches(other, "the switched sibling stayed separate");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe);
        Checkpoint(direct.context()).matches(replay, "same pressure inputs match HP, PP, RNG, timers, buckets and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    const auto pressure = [&](bool blocked) {
        const int before_hp = pet(replay, kOwner).hp();
        const int before_pp = pet(replay, kFoe).skills[0].pp;
        const auto begin = replay.tape_.samples().size();
        both(Action::Skip, Action::SelectSkill);
        check_pressure(replay, before_hp, before_pp, begin, blocked);
    };
    pressure(true);
    pressure(false);
    both(Action::SelectSkill, Action::Skip);
    CHECK_EQ(charge(replay), 1, "a genuine recast reissued one charge");
    pressure(true);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ward();
}
