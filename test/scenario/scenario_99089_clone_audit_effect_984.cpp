// Effect 984: real 33820 [984:2] grants next-round priority only
// after an actual nonlethal hit. A surviving faster foe proves order.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 33820;
constexpr int kBasic = 10037;

std::array<SeerRobot, 2> fixture(bool lethal = false) {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 100, 100, 2500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 2500);
    auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 200, 100, 2500);
    if (lethal) foe.hp() = 1;
    const auto foe_reserve = scenario::make_pet(4, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 190, 100, 2500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, foe_reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_node(const BattleContext& ctx) {
    for (const auto& [key, n] : ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kOwner)) {
        (void)key;
        if (n.getEffectId() == 984 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* n = live_node(ctx);
    CHECK(n, "984 clone materialized the actual nonlethal next-round priority node");
    CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == 1 && n->source_id_ == 984 &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_, "the original one-round source and owned scope survive");
    const auto& e = *n->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, 0, 2} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
          "the exact next-round priority payload uses the audited cast identity");
}

EffectFn cast(Source& source, bool lethal) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 984, {2}).logic;
    CHECK(move.id == kMove && move.accuracy == 96 && !move.must_hit && move.priority == 0 &&
              move.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_AFTER_ACTION,
          "the whole original DB attack keeps its unmodified priority and post-red gate");
    CHECK(move.selection_effects().size() == 1 && Skills::is_base_priority_effect(move.selection_effects().front().effect),
          "984 does not add an unsupported selection-period node");
    const int start = ctx.roundCount + 1;
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    const int target_hp = ctx.seerRobot[kFoe].elfPets[0].hp();
    CHECK(move.pp == pp - 1 && target_hp < hp, "the real carrier hit and spent one PP");
    if (lethal) {
        CHECK_EQ(target_hp, 0, "the low-HP control really lost the original target");
        CHECK(!live_node(ctx), "a true lethal hit did not grant the nonlethal priority bonus");
    } else {
        fresh_decision(ctx);
        CHECK(target_hp > 0, "the original target survived the attack");
        check_window(ctx, start, fn);
    }
    return fn;
}

void test_nonlethal() {
    Source killed(fixture(true), 1234u);
    cast(killed, true);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother, false);
    CHECK(cast(direct, false) == fn, "both source and direct play established the same post-hit node");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same actual nonlethal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the successor branch retained the live +2 window");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_node(other), "the sibling switched and lost its own on-stage bonus");
    parked.matches(root, "the switched sibling did not clear the mother");
    parked.matches(replay, "the switched sibling did not clear the other fork");
    const Checkpoint switched(other);

    for (bool priority : {true, false}) {
        const Checkpoint control(direct.context());
        const int owner_hp = pet(replay, kOwner).hp();
        const int foe_hp = pet(replay, kFoe).hp();
        submit(*fork, kOwner, Action::SelectSkill, 1);
        submit(*fork, kFoe, Action::SelectSkill);
        fresh_decision(replay);
        control.matches(direct.context(), "using the fork did not advance its direct control");
        parked.matches(root, "resolving or expiring the matched window did not change its source");
        switched.matches(other, "the switch branch stayed independent");
        submit(direct, kOwner, Action::SelectSkill, 1);
        submit(direct, kFoe, Action::SelectSkill);
        Checkpoint(direct.context()).matches(replay, "same real actions reconcile order, HP, PP, timers, RNG, buckets and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(replay.ws.preemptive_level[kOwner], priority ? 2 : 0, "only the authentic following round has +2 priority");
        CHECK(replay.ws.preemptive_right == (priority ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
              "the slower owner wins only while the persistent bonus is actually live");
        CHECK(pet(replay, kOwner).hp() < owner_hp && pet(replay, kFoe).hp() < foe_hp, "both actual zero-base-priority attacks landed");
        CHECK(!live_node(replay), "the decision after the single boosted round is outside the window");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_nonlethal();
}
