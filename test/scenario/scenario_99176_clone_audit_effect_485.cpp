// Effect 485: full real 15549 [485] clears actual boosts and then
// restores only the caster's true missing HP, never on a failed clear.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 15549, kBasic = 10037, kDance = 20010, kAgility = 20017, kProtect = 28755;
constexpr int kAtk = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr int kMaxHp = 2500;

enum class Setup { Boosted, Plain, Protected };

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kDance, kAgility, kBasic, kProtect, kBasic}, 100, 100, 5000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kDance, kAgility, kBasic, kProtect, kBasic}, 90, 100, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void foe_turn(auto& fight, Action action, int slot = 0) {
    submit(fight, kOwner, Action::Skip);
    submit(fight, kFoe, action, slot);
    fresh_decision(fight.context());
}

int cast(auto& fight, bool clears) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const int hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp(), pp = move.pp;
    const int old_atk = ctx.ability_levels[kFoe][kAtk], old_speed = ctx.ability_levels[kFoe][kSpeed];
    CHECK(hp < kMaxHp, "real prior red damage leaves the caster below maximum HP");
    const int expected = clears ? kMaxHp - hp : 0;
    const int slots = (old_atk > 0 ? 1 : 0) + (old_speed > 0 ? 1 : 0);
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, Action::SelectSkill);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).hp() < foe_hp, "the full attack hit and paid a real PP in either case");
    CHECK(ctx.ability_levels[kFoe][kAtk] == (clears ? 0 : old_atk) &&
              ctx.ability_levels[kFoe][kSpeed] == (clears ? 0 : old_speed),
          "real positive stages clear exactly when permitted");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.actor == -1 && e.target == kFoe && e.amount == slots && e.stat_loss_kind == 0;
    }), int(clears), "the genuine successful clear removes exactly the previously positive stages");
    CHECK_EQ(pet(ctx, kOwner).hp(), hp + expected, "only a successful clear actually restored all previously missing HP");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], expected, "the actual restoration ledger records the applied capped heal");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == expected;
    }), int(clears), "the real heal event exists exactly for a successful clear");
    return expected;
}

int prepare(Source& fight, Setup setup) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Special && move.must_hit && move.power == 130 &&
              move.accuracy == 100 && move.priority == 0 && move.carryEffects.empty(),
          "use original full 15549 with its actual hit rules");
    check_native(move, 485, {});
    check_native(pet(ctx, kFoe).skills[0], 4, {kAtk, 100, 2});
    check_native(pet(ctx, kFoe).skills[1], 4, {kSpeed, 100, 2});
    const auto boost = setup == Setup::Plain ? Action::Skip : Action::SelectSkill;
    foe_turn(fight, boost, 0);
    foe_turn(fight, boost, 1);
    CHECK(ctx.ability_levels[kFoe][kAtk] == (setup == Setup::Plain ? 0 : 2) &&
              ctx.ability_levels[kFoe][kSpeed] == (setup == Setup::Plain ? 0 : 2),
          "the opposing original attribute skills establish the only boosts");
    foe_turn(fight, Action::SelectSkill, 2);
    foe_turn(fight, setup == Setup::Protected ? Action::SelectSkill : Action::Skip, 3);
    CHECK_EQ(ctx.is_immune(kFoe, ImmunityType::STAT_CLEAR, State::BATTLE_FIRST_SKILL_EFFECT), setup == Setup::Protected,
             "only the genuine full 28755 case protects the target's positive stages");
    return cast(fight, setup == Setup::Boosted);
}

void test_heal() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), plain(fixture(), 1234u), warded(fixture(), 1234u);
    const int no_boost = prepare(plain, Setup::Plain), immune = prepare(warded, Setup::Protected);
    const int restored = prepare(mother, Setup::Boosted), same_restored = prepare(direct, Setup::Boosted);
    CHECK(no_boost == 0 && immune == 0 && restored > 0 && same_restored == restored,
          "the positive and two true negative cases really exercised different conditions");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent straight play reached the same actual full heal");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], restored, "485 clone materialized the true capped restoration ledger");
    parked.matches(replay, "only the real effect-produced state was cloned");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    foe_turn(*sibling, Action::ChoosePet, 1);
    foe_turn(*sibling, Action::SelectSkill, 2);
    const int sibling_heal = cast(*sibling, false);
    CHECK(other.on_stage[kFoe] == 1 && sibling_heal == 0 && pet(other, kOwner).hp() < kMaxHp,
          "the real reserve's unboosted attack creates only its own unhealed branch HP");
    parked.matches(root, "the switched sibling cannot consume the original heal ledger");
    parked.matches(replay, "the switched sibling cannot alter the replay's exact HP");
    const Checkpoint switched(other);
    const auto paired = [&](auto act) {
        const Checkpoint before(direct.context());
        act(*fork);
        before.matches(direct.context(), "independent straight play did not advance with the replay");
        parked.matches(root, "the original real heal and HP are unchanged");
        switched.matches(other, "the reserve branch remains independent");
        act(direct);
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, stages, buckets, RNG and tape match the independent continuation");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    paired([](auto& f) { foe_turn(f, Action::SelectSkill, 0); });
    paired([](auto& f) { foe_turn(f, Action::SelectSkill, 2); });
    paired([](auto& f) { const int amount = cast(f, true); CHECK(amount > 0, "a later real clear also produces an independent capped heal"); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_heal();
}
