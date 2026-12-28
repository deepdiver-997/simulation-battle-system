// Effect 450: real DB move 22129, sole [450:100,500], inherent sure-hit.
// heal_drain.cpp draws once from the live context's closed integer range,
// then heal_impl clamps the request to missing HP. Use only real casts in
// both battles; a copied RNG is a read-only oracle, not a source of outcomes.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 450;
constexpr int kMove = 22129;
constexpr int kBasic = 10037;
constexpr int kLow = 100;
constexpr int kHigh = 500;
constexpr int kMaxHp = 1200;
constexpr int kInitialHp = 950;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    auto caster = scenario::make_pet(1, "audit caster", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 80, kMaxHp);
    caster.hp() = kInitialHp;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 150, 80, kMaxHp);
    const auto foe = scenario::make_pet(3, "audit foe", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 80, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 &&
              skill.must_hit && skill.accuracy == 100 && skill.priority == 0 && skill.maxPP == 10,
          "use the unchanged sure-hit attribute carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "no selection or carry clauses other than base priority");
    const auto& effect = check_native(skill, kEffect, {kLow, kHigh});
    CHECK(skill.effectBranches().size() == 1 && effect.left_round == 0 &&
              effect.logic == EffectFactory::getInstance().getEffect(kEffect).logic &&
              skill.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the original 450 payload uses the single native action node");
}

struct Heal { int rolled; int restored; };

Heal cast_heal(BattleContext& ctx, auto run_round) {
    const int before_hp = ctx.getPet(kOwner).hp();
    const int foe_hp = ctx.getPet(kFoe).hp();
    const int round = ctx.roundCount;
    const int pp = ctx.getPet(kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    const auto legacy_state = sbs_rand_state();
    auto oracle = ctx.rng();
    const int rolled = kLow + oracle.next() % (kHigh - kLow + 1);
    const int restored = std::min(kMaxHp - before_hp, rolled);

    run_round();
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "each cast completes one real round");
    CHECK_EQ(ctx.getPet(kOwner).skills[0].pp, pp - 1, "each original DB cast spends one PP even when full");
    CHECK_EQ(ctx.rng().draw_count(), oracle.draw_count(), "450 consumed exactly one local range draw");
    CHECK_EQ(ctx.rng().state(), oracle.state(), "the live RNG advanced by the same draw as its snapshot");
    CHECK_EQ(sbs_rand_state(), legacy_state, "no cast consulted the compatibility RNG");
    CHECK_EQ(ctx.getPet(kOwner).hp(), before_hp + restored, "actual HP gain is the roll capped by the deficit");
    CHECK_EQ(ctx.getPet(kFoe).hp(), foe_hp, "the original attribute skill did not damage the opponent");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], restored, "the workspace records actual gain, not the nominal roll");
    CHECK_EQ(ctx.ws.last_heal_amount[kFoe], 0, "450 did not write the opposing heal ledger");

    const int healing_events = count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_HEAL_RESTORED) return false;
        CHECK(e.target == kOwner && e.amount == restored && e.state == static_cast<int>(State::BATTLE_FIRST_SKILL_EFFECT),
              "the heal event records actual caster restoration at skill effect timing");
        return true;
    });
    CHECK_EQ(healing_events, restored > 0 ? 1 : 0, "a full-HP cast still rolls but emits no heal");
    return {rolled, restored};
}

void test_random_heal() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    auto& root = mother.context();
    const auto first = [](Source& battle) {
        check_carrier(battle.context().getPet(kOwner).skills[0]);
        return cast_heal(battle.context(), [&] {
            submit(battle, kOwner, Action::SelectSkill);
            submit(battle, kFoe, Action::Skip);
        });
    };
    const auto initial = first(mother);
    const auto direct_initial = first(direct);
    CHECK(initial.restored > 0 && initial.restored == initial.rolled && root.getPet(kOwner).hp() < kMaxHp,
          "seeded first cast is unclamped but leaves another deficit");
    CHECK_EQ(direct_initial.restored, initial.restored, "independent direct play produced the same initial heal");
    const auto parked_draws = root.rng().draw_count();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent direct FSM reached the parked heal decision");

    auto fork = mother.clone();
    auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], initial.restored,
             "450 clone retained the nonzero actual-heal ledger in ws");
    parked.matches(replay, "post-heal clone retained both HP and RNG state");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kOwner], 1, "only the sibling switched");
    CHECK_EQ(swapped.getPet(kOwner).hp(), kMaxHp, "the reserve retained its own full HP");
    CHECK_EQ(swapped.ws.last_heal_amount[kOwner], 0, "the switched branch reset only its own heal ledger");
    parked.matches(root, "switch in sibling did not change the mother");
    parked.matches(replay, "switch in sibling did not change the replay fork");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork input did not advance direct play");
        parked.matches(root, "the source stays parked between cloned inputs");
        CHECK_EQ(root.rng().draw_count(), parked_draws, "the fork never consumed a source draw");
        CHECK_EQ(root.ws.last_heal_amount[kOwner], initial.restored, "the fork never changed the source ledger");
        switched.matches(swapped, "the switched sibling stays at its own decision");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "same real input and dice stream as the independent FSM");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "live draw counts agree");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "actual heal ledgers agree");
    };
    const auto follow = [&] {
        return cast_heal(replay, [&] {
            both(kOwner, Action::SelectSkill);
            both(kFoe, Action::Skip);
        });
    };
    const auto capped = follow();
    CHECK(capped.restored > 0 && capped.restored < capped.rolled && replay.getPet(kOwner).hp() == kMaxHp,
          "the first replay heals only a small deficit rather than its entire roll");
    const auto full = follow();
    CHECK(full.rolled >= kLow && full.restored == 0 && replay.getPet(kOwner).hp() == kMaxHp,
          "the second replay rolls normally but restores nothing at full HP");
    fresh_decision(direct.context());
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_random_heal();
}
