// Effect 885: DB move 29066 carries only [885] with [2]. stat_dispel.cpp
// compares current absolute HP at each cast: strictly higher gives +4 to
// all six stages; equal or lower gives +2. The higher fixture starts at
// equal percentages (601/1202 vs 600/1200), but not equal absolute HP.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 29066;
constexpr int kEffect = 885;
constexpr int kBase = 2;
constexpr int kAttack = 10037;
constexpr State kCast = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr unsigned kSeed = 1234u;

struct HpCase {
    const char* name;
    int owner_hp;
    int owner_max;
    int foe_hp;
    int foe_max;
    int first_delta;
    int attacker;
    int second_delta;
    bool equal_fraction;
};

constexpr HpCase kCases[]{
    {"one HP higher at equal percentages", 601, 1202, 600, 1200, 4, kFoe,   2, true},
    {"equal HP at unequal percentages",    600, 1200, 600, 1000, 2, kOwner, 4, false},
    {"one HP lower despite higher percent", 599, 1000, 600, 1600, 2, kFoe,  2, false},
};

std::array<SeerRobot, 2> fixture(const HpCase& probe) {
    auto owner = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack},
                                    200, 100, probe.owner_max);
    auto foe = scenario::make_pet(2, "audit opponent", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                  120, 100, probe.foe_max);
    owner.hp() = probe.owner_hp;
    foe.hp() = probe.foe_hp;
    const auto reserve = scenario::make_pet(3, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                            160, 100, probe.owner_max);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.must_hit && skill.accuracy == 95 &&
              skill.power == 0 && skill.priority == 0 && skill.maxPP == 5 && skill.carryEffects.empty(),
          "use the complete, unmodified DB carrier 29066");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is registered at selection");
    const auto& branches = skill.effectBranches();
    const auto& clause = check_native(skill, kEffect, {kBase});
    CHECK(branches.size() == 1 && branches.at(SkillExecResult::HIT).front().registerState == kCast &&
              clause.left_round == 0, "885 is the sole native, immediate HIT clause");
}

int hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].hp();
}

void check_levels(const BattleContext& ctx, int level) {
    for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat], level, "authoritative owner stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kOwner][stat], level, "owner stage view agrees in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kFoe][stat], 0, "885 does not boost its opponent");
        CHECK_EQ(ctx.ws.view_levels[kFoe][stat], 0, "the foe's stage view remains unmodified");
    }
}

void check_boost(const BattleContext& ctx, std::size_t begin, int delta, int total) {
    std::array<int, BattleContext::kAbilityLevelSlotCount> seen{};
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (event.type != EventType::EVENT_STAT_CHANGED) continue;
            CHECK(delta > 0 && event.target == kOwner && event.stat_index >= 0 &&
                      event.stat_index < BattleContext::kAbilityLevelSlotCount,
                  "885 mutates only the six caster slots, and only on a real cast");
            CHECK_EQ(event.state, static_cast<int>(kCast), "885 is immediate at the real first skill-effect timing");
            CHECK_EQ(event.level_delta, delta, "the actual level delta reflects current absolute HP");
            CHECK_EQ(event.level_after, total, "the event records the actual stage after the increase");
            ++seen[event.stat_index];
        }
    }
    for (int n : seen) CHECK_EQ(n, delta > 0 ? 1 : 0, "one boost per slot, including Accuracy; no delayed boost");
    check_levels(ctx, total);
}

void open(Source& battle, const HpCase& probe) {
    auto& ctx = battle.context();
    const auto& owner = ctx.getPet(kOwner);
    const auto& foe = ctx.getPet(kFoe);
    check_carrier(owner.skills[0]);
    check_levels(ctx, 0);
    CHECK_EQ(owner.hp(), probe.owner_hp, probe.name);
    CHECK_EQ(foe.hp(), probe.foe_hp, probe.name);
    const int owner_max = owner.numericalBase[NumericalPropertyIndex::HP];
    const int foe_max = foe.numericalBase[NumericalPropertyIndex::HP];
    CHECK_EQ(owner_max, probe.owner_max, "the caster's HP denominator is unchanged");
    CHECK_EQ(foe_max, probe.foe_max, "the foe's HP denominator is unchanged");
    CHECK_EQ(owner.hp() * foe_max == foe.hp() * owner_max, probe.equal_fraction,
             "compare exact HP fractions by cross multiplication, not rounded percentages");
    const auto begin = ctx.tape_.samples().size();
    const int pp = owner.skills[0].pp;
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(hp(ctx, kOwner), probe.owner_hp, "the opening cast did not change caster HP");
    CHECK_EQ(hp(ctx, kFoe), probe.foe_hp, "the opening cast did not change foe HP");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "the native carrier spent one PP");
    check_boost(ctx, begin, probe.first_delta, probe.first_delta);
}

void test_hp_compare(const HpCase& probe) {
    Source mother(fixture(probe), kSeed);
    Source direct(fixture(probe), kSeed);
    open(mother, probe);
    open(direct, probe);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent same-seed FSM reached the same HP comparison result");

    // MUT: skip BattleCloneFieldOrdinal::ability_levels on this materialization.
    // The raw hit stage must differ even if ws still has the copied view.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][kAbilityLevelIndexHit], probe.first_delta,
             "fork materialized the authoritative nonzero Accuracy stage from 885");
    check_levels(replay, probe.first_delta);
    parked.matches(replay, "fork retained all stages from the real 885 cast");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the divergent sibling moved to its reserve");
    check_levels(switched, 0);
    parked.matches(root, "sibling switching did not reset the mother's stages");
    parked.matches(replay, "sibling switching did not reset replay stages");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "advancing the fork left independent play untouched");
        parked.matches(root, "advancing the fork left the mother untouched");
        sibling_parked.matches(switched, "advancing the fork left the switched sibling untouched");
        check_levels(root, probe.first_delta);
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "independent same-seed FSM agrees after each input");
        for (int p = 0; p < 2; ++p) {
            for (int stat = 0; stat < BattleContext::kAbilityLevelSlotCount; ++stat) {
                CHECK_EQ(replay.ability_levels[p][stat], direct.context().ability_levels[p][stat],
                         "authoritative stages also agree");
            }
        }
    };
    const int start = replay.roundCount;
    const int carrier_pp = replay.seerRobot[kOwner].elfPets[0].skills[0].pp;
    const bool owner_attacks = probe.attacker == kOwner;
    const int target = 1 - probe.attacker;
    const int hp_before = hp(replay, target);
    auto begin = replay.tape_.samples().size();
    both(kOwner, owner_attacks ? Action::SelectSkill : Action::Skip, owner_attacks ? 1 : 0);
    both(kFoe, owner_attacks ? Action::Skip : Action::SelectSkill);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, start + 1, "the attack probe advanced one replay round");
    const int lost = hp_before - hp(replay, target);
    CHECK(lost > 1, "a real attack opened a deficit larger than the original one-HP boundary");
    CHECK_EQ(count_events(replay, begin, [&](const BattleEvent& event) {
        return event.type == EventType::EVENT_TAKE_DAMAGE && event.actor == probe.attacker && event.target == target &&
               event.damage_kind == static_cast<int>(DamageKind::NORMAL) && event.amount == lost;
    }), 1, "the HP change came from a real red hit, not an injected setup mutation");
    check_boost(replay, begin, 0, probe.first_delta);
    CHECK_EQ(replay.seerRobot[kOwner].elfPets[0].skills[0].pp, carrier_pp, "no carrier cast on the attack round");

    // The formerly equal case is now higher, and the formerly higher case
    // is now lower. The next native cast must evaluate the current pair again.
    CHECK_EQ(hp(replay, kOwner) > hp(replay, kFoe), probe.second_delta == 4,
             "post-attack current HP is on the intended side of the threshold");
    CHECK(hp(replay, kOwner) != hp(replay, kFoe), "the attack removed the equality boundary before recasting");
    const int owner_after_hit = hp(replay, kOwner);
    const int foe_after_hit = hp(replay, kFoe);
    begin = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK_EQ(replay.roundCount, start + 2, "both replay rounds completed after the fork");
    check_boost(replay, begin, probe.second_delta, probe.first_delta + probe.second_delta);
    CHECK_EQ(hp(replay, kOwner), owner_after_hit, "the second cast preserved caster HP");
    CHECK_EQ(hp(replay, kFoe), foe_after_hit, "the second cast preserved foe HP");
    CHECK_EQ(replay.seerRobot[kOwner].elfPets[0].skills[0].pp, carrier_pp - 1, "the real second cast spent PP");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    for (const auto& probe : kCases) test_hp_compare(probe);
}
