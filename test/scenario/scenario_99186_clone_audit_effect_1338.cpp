// Effect 1338: full 26134 [1338,894,843]. A real lone Accuracy
// decline doubles all six self boosts; blocked or absent decline does not.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMaxHp = 2800;
constexpr int kMove = 26134, kDrop = 10836, kAttack = 10037, kMist = 20012, kAgility = 20017;
constexpr int kAccuracy = 5, kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED), kDrain = 400;

enum class Setup { Decline, Plain, Mist };

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kDrop, kAttack, kAttack, kAttack}, 200, 100, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kAttack, kMist, kAgility, kAttack, kAttack}, 100, 1200, 5000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kAttack, kMist, kAgility, kAttack, kAttack}, 90, 1200, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void levels(const BattleContext& ctx, int all, int accuracy) {
    for (int slot = 0; slot < BattleContext::kAbilityLevelSlotCount; ++slot) {
        CHECK_EQ(ctx.ability_levels[kOwner][slot], all, "1338 clone materialized the actual doubled native self stages");
        CHECK_EQ(ctx.ws.view_levels[kOwner][slot], all, "the damage and hit views agree with the real self stages");
    }
    CHECK_EQ(ctx.ability_levels[kFoe][kAccuracy], accuracy, "the original Accuracy decline remains on its true target only");
}

void cast(auto& fight, int previous, int delta, bool switch_target = false) {
    const auto& ctx = fight.context();
    const int slot = switch_target ? 1 : ctx.on_stage[kFoe];
    const int old_foe_hp = ctx.seerRobot[kFoe].elfPets[slot].hp();
    const int hp = pet(ctx, kOwner).hp(), pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    CHECK(hp < old_foe_hp, "the unchanged 894 coeffect uses its actual doubled fixed drain here");
    submit(fight, kOwner, Action::SelectSkill);
    submit(fight, kFoe, switch_target ? Action::ChoosePet : Action::Skip, switch_target ? 1 : 0);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == slot && pet(ctx, kOwner).skills[0].pp == pp - 1,
          "the full authentic attribute move landed on the chosen target with its real PP cost");
    CHECK_EQ(old_foe_hp - pet(ctx, kFoe).hp(), kDrain, "real 894 coeffect causes its original fixed drain with no red damage");
    CHECK_EQ(pet(ctx, kOwner).hp() - hp, std::min(kMaxHp - hp, kDrain), "original 894 restorative part is not stripped");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.level_delta == delta;
    }), BattleContext::kAbilityLevelSlotCount, "exactly the six genuine native stage changes have this branch's magnitude");
    levels(ctx, previous + delta, delta == 2 ? -1 : 0);
}

void prepare(Source& source, Setup setup) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100 &&
              move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(), "use the unmodified full DB carrier");
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.effectBranches().size() == 1 && hit.size() == 3, "all three original clauses are assembled");
    const auto clause = [&](std::size_t i, int id, std::vector<int> args) {
        const auto& e = hit[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !e.args.extra && e.args.owned_int_args == args,
              "exact original native payload for " << id);
    };
    clause(0, 1338, {kOwner, kFoe, 1});
    clause(1, 894, {kOwner, kFoe, 200});
    clause(2, 843, {kOwner, kFoe, 2, 2});
    check_native(pet(ctx, kOwner).skills[1], 5, {kAccuracy, 100, -1});
    check_native(pet(ctx, kFoe).skills[1], 47, {5});
    check_native(pet(ctx, kFoe).skills[2], 4, {kSpeed, 100, 2});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(kMaxHp - pet(ctx, kOwner).hp() >= kDrain, "real opposing red created a genuine missing-HP gap");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, setup == Setup::Decline ? Action::Skip : Action::SelectSkill, setup == Setup::Mist ? 1 : 2);
    fresh_decision(ctx);
    submit(source, kOwner, setup == Setup::Plain ? Action::Skip : Action::SelectSkill, 1);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kAccuracy], setup == Setup::Decline ? -1 : 0,
             "the real sixth-slot decline only lands without genuine Mist");
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], setup == Setup::Plain ? 2 : 0, "a real boost alone does not count as a decline");
    cast(source, 0, setup == Setup::Decline ? 2 : 1);
}

void attack(auto& fight, int priority) {
    const auto& ctx = fight.context();
    const int hp = pet(ctx, kFoe).hp(), pp = pet(ctx, kOwner).skills[2].pp;
    submit(fight, kOwner, Action::SelectSkill, 2);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && pet(ctx, kOwner).skills[2].pp == pp - 1, "original follow-up attack actually landed");
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], priority, "original 843 priority is retained through its real window and does not linger");
}

void test_boost() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), plain(fixture(), 1234u), warded(fixture(), 1234u);
    prepare(plain, Setup::Plain);
    prepare(warded, Setup::Mist);
    prepare(mother, Setup::Decline);
    prepare(direct, Setup::Decline);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent genuine conditions produced the same original boost and coeffects");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    levels(replay, 2, -1);
    parked.matches(replay, "the original stat magnitudes were actually materialized");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    cast(*sibling, 2, 1, true);
    parked.matches(root, "the neutral switched target did not change the original double boost");
    parked.matches(replay, "switching the alternate target did not change the replay");
    const Checkpoint switched(other);
    for (const int priority : {2, 2, 0}) {
        const Checkpoint before(direct.context());
        attack(*fork, priority);
        levels(replay, 2, -1);
        before.matches(direct.context(), "replay did not advance the independently played game");
        parked.matches(root, "replay did not change the original actual boost");
        switched.matches(other, "replay did not change the independent neutral-target boost");
        attack(direct, priority);
        Checkpoint(direct.context()).matches(replay, "actual stages, HP, PP, live buckets, RNG and tape match through genuine expiry");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_boost();
}
