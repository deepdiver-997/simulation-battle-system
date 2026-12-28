// Effect 1397: full 26517 [1397,894,843] tests the strict half-HP
// boundary with actual red damage before casting, not a seeded HP override.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 26517, kAttack = 10037;
constexpr int kDrain = 400;

std::array<SeerRobot, 2> fixture(int max_hp) {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 100, max_hp);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 180, 100, max_hp);
    const auto foe = scenario::make_pet(3, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 100, 1400, 5500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int pressure(Source& fight) {
    const auto& ctx = fight.context();
    const int hp = pet(ctx, kOwner).hp(), pp = pet(ctx, kFoe).skills[0].pp;
    submit(fight, kOwner, Action::Skip);
    submit(fight, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    const int paid = hp - pet(ctx, kOwner).hp();
    CHECK(paid > kDrain && pet(ctx, kOwner).hp() > 0 && pet(ctx, kFoe).skills[0].pp == pp - 1,
          "the genuine original red move created an uncapped missing-HP gap, without killing the caster");
    return paid;
}

void check_levels(const BattleContext& ctx, int amount) {
    for (int slot = 0; slot < BattleContext::kAbilityLevelSlotCount; ++slot) {
        CHECK_EQ(ctx.ability_levels[kOwner][slot], amount, "1397 clone retained the exact true boost in every canonical stat slot");
        CHECK_EQ(ctx.ws.view_levels[kOwner][slot], amount, "the real resulting view agrees with the canonical stage");
    }
}

void check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 95 && move.must_hit &&
              move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(), "26517 is the unchanged real original carrier");
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(hit.size() == 3 && move.effectBranches().size() == 1, "keep both genuine coeffects on the same carrier");
    const auto clause = [&](std::size_t index, int id, std::vector<int> args) {
        const auto& e = hit[index].effect;
        CHECK(EffectFactory::is_clone_audited(e) && !e.args.extra && e.id == id && e.args.owned_int_args == args,
              "full native clause and exact payload retained for " << id);
    };
    clause(0, 1397, {kOwner, kFoe, 1, 2});
    clause(1, 894, {kOwner, kFoe, 200});
    clause(2, 843, {kOwner, kFoe, 2, 2});
}

void cast(auto& fight, int hp_cap, int old_level, int delta) {
    const auto& ctx = fight.context();
    const int hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp(), pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    CHECK_EQ(hp * 2 < hp_cap, delta == 2, "the genuine pre-cast HP establishes the strict less-than-half branch");
    submit(fight, kOwner, Action::SelectSkill);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "the real full carrier paid a finite PP");
    CHECK_EQ(foe_hp - pet(ctx, kFoe).hp(), kDrain, "the independent original 894 low-relative-HP coeffect drains real fixed HP");
    CHECK_EQ(pet(ctx, kOwner).hp() - hp, std::min(hp_cap - hp, kDrain), "actual 894 returned only the eligible drained HP");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.level_delta == delta;
    }), BattleContext::kAbilityLevelSlotCount, "actual stage events match the original 1397 magnitude");
    check_levels(ctx, old_level + delta);
}

void attack(auto& fight, int priority) {
    const auto& ctx = fight.context();
    const int hp = pet(ctx, kFoe).hp(), pp = pet(ctx, kOwner).skills[1].pp;
    submit(fight, kOwner, Action::SelectSkill, 1);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && pet(ctx, kOwner).skills[1].pp == pp - 1, "real follow-up landed and paid PP");
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], priority, "the complete 843 coeffect grants genuine runtime priority only in its window");
}

void test_threshold() {
    Source measure(fixture(4000), 1234u);
    const int red = pressure(measure);
    const int low_max = red * 2 - 1, exact_max = red * 2, high_max = red * 2 + 1;
    Source mother(fixture(low_max), 1234u), direct(fixture(low_max), 1234u), exact(fixture(exact_max), 1234u), high(fixture(high_max), 1234u);
    for (Source* source : {&mother, &direct, &exact, &high}) {
        check_carrier(pet(source->context(), kOwner).skills[0]);
        const int paid = pressure(*source);
        CHECK_EQ(paid, red, "baseline max HP variations do not change the unchanged real red attack roll");
    }
    CHECK_EQ(2 * pet(exact.context(), kOwner).hp(), exact_max, "the real red hit reaches exactly half without manually setting current HP");
    cast(exact, exact_max, 0, 1);
    cast(high, high_max, 0, 1);
    cast(mother, low_max, 0, 2);
    cast(direct, low_max, 0, 2);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "true directly played low-health dual boost matches before branching");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_levels(replay, 2);
    parked.matches(replay, "the exact actual stages, healing and priority bucket survived the branch");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "the alternate branch really switched to a fresh target");
    check_levels(other, 0);
    attack(*sibling, 0);
    parked.matches(root, "the switched sibling did not consume original stages or priority");
    parked.matches(replay, "the switched sibling did not advance replay");
    const Checkpoint switched(other);
    for (const int priority : {2, 2, 0}) {
        const Checkpoint before(direct.context());
        attack(*fork, priority);
        before.matches(direct.context(), "replay attack did not advance independent straight play");
        parked.matches(root, "real cloned attacks did not change the original");
        switched.matches(other, "real cloned attacks did not advance the switched sibling");
        attack(direct, priority);
        Checkpoint(direct.context()).matches(replay, "genuine HP, PP, stages, buckets, RNG and tape match through priority expiry");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers match");
        check_levels(replay, 2);
    }
    CHECK(pet(replay, kOwner).hp() * 2 > low_max, "only the actual first accompanying heal raised HP above the threshold");
    cast(*fork, low_max, 2, 1);
    cast(direct, low_max, 2, 1);
    Checkpoint(direct.context()).matches(replay, "later true higher-HP cast does not incorrectly double after cloning");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_threshold();
}
