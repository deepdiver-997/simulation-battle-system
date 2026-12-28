// Effect 481: real 23009 [481:1,3] applies a persistent one-round
// +3 only to a selected attack, never to a genuine attribute skill.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 23009;
constexpr int kBasic = 10037;
constexpr int kAgility = 20017;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kAgility, kBasic, kBasic}, 80, 100, 2800);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 200, 100, 2800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_node(const BattleContext& ctx) {
    for (const auto& [key, n] : ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kOwner)) {
        (void)key;
        if (n.getEffectId() == 481 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* n = live_node(ctx);
    CHECK(n, "481 clone materialized the original live attack-only priority node");
    CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == 1 && n->source_id_ == 481 &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_, "the single next-round window keeps scope and source");
    const auto& e = *n->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, 3} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{3}), "the actual timed bonus has the audited identity and original tagged owned data");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 481, {1, 3}).logic;
    CHECK(move.id == kMove && move.priority == 0 && move.type == SkillType::Attribute && move.must_hit,
          "the full original DB carrier is a zero-base-priority attribute move");
    CHECK(move.selection_effects().size() == 1 && Skills::is_base_priority_effect(move.selection_effects().front().effect),
          "only the existing base-priority function is in the selection phase");
    check_native(pet(ctx, kOwner).skills[2], 4, {kSpeed, 100, 2});
    const int start = ctx.roundCount + 1;
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the true carrier actually cast");
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], 0, "the cast round does not get its own next-round bonus");
    check_window(ctx, start, fn);
    return fn;
}

void test_attack_only() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "direct play created the same live priority identity");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the fresh next-round decision agrees with direct play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the branch kept the actual attack-only priority bonus");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::SelectSkill, 2);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(other);
    CHECK(other.ws.preemptive_level[kOwner] == 0 && other.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_2 &&
              other.ability_levels[kOwner][kSpeed] == 2, "the genuine attribute move still acted second, with no copied +3 bonus");
    parked.matches(root, "the distinct attribute choice did not change the original window");
    parked.matches(replay, "the distinct attribute choice did not advance the other fork");
    const Checkpoint sibling_parked(other);

    for (bool boosted : {true, false}) {
        const int owner_hp = pet(replay, kOwner).hp();
        const int foe_hp = pet(replay, kFoe).hp();
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, 1);
        submit(*fork, kFoe, Action::SelectSkill);
        fresh_decision(replay);
        before.matches(direct.context(), "fork inputs did not advance the independent control");
        parked.matches(root, "the source window remained at its original decision");
        sibling_parked.matches(other, "the alternate attribute outcome stayed isolated");
        submit(direct, kOwner, Action::SelectSkill, 1);
        submit(direct, kFoe, Action::SelectSkill);
        Checkpoint(direct.context()).matches(replay, "same genuine attacks, order, HP, PP, timers, RNG, and buckets agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(replay.ws.preemptive_level[kOwner], boosted ? 3 : 0, "only the original next-round attacking choice adds +3");
        CHECK(replay.ws.preemptive_right == (boosted ? PreemptiveRight::SEER_ROBOT_1 : PreemptiveRight::SEER_ROBOT_2),
              "the slower owner's actual order reverses only while the copied modifier is active");
        CHECK(pet(replay, kOwner).hp() < owner_hp && pet(replay, kFoe).hp() < foe_hp, "both actual attack decisions used red damage");
        CHECK(!live_node(replay), "the copied one-round bonus expires normally");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_attack_only();
}
