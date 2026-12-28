// Effect 1647: complete real 29373 [1283,1647,58,843] drains after
// skill use, with a second drain below half HP and true damage when a
// pink-damage ward is active. Keep the original nominal restoration.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 29373;
constexpr int kBasic = 10037;
constexpr int kAgility = 20017;
constexpr int kOwnerMax = 4000;
constexpr int kFoeMax = 3600;
constexpr int kDrain = kFoeMax / 3;
constexpr std::array<State, 2> kTimings{State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION};

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAgility, kBasic, kBasic, kBasic}, 200, 100, kOwnerMax);
    owner.hp() = 500;
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kFoeMax);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

EffectFn check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 95 && move.must_hit,
          "use the whole actual unmodified DB carrier");
    const auto& nodes = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(nodes.size(), 4u, "all authentic clauses remain assembled");
    const auto clause = [&](int i, int id, std::initializer_list<int> args) {
        const auto& e = nodes[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  e.args.owned_int_args.size() == args.size() + 2 &&
                  std::equal(args.begin(), args.end(), e.args.owned_int_args.begin() + 2),
              "the exact original DB slice is used for clause " << id);
    };
    clause(0, 1283, {1});
    clause(1, 1647, {4, 3, 2, 170});
    clause(2, 58, {2});
    clause(3, 843, {2, 2});
    return nodes[1].effect.logic;
}

const ContinuousEffect* live_tick(const BattleContext& ctx, State timing) {
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() == 1647 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
            node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    for (const auto timing : kTimings) {
        const auto* node = live_tick(ctx, timing);
        CHECK(node, "1647 clone materialized both live drain nodes in skills_effects");
        CHECK(node->source_id_ == 1647 && node->scope_ == EffectScope::ON_STAGE && !node->once_ &&
                  node->getRegisteredRound() == start && node->getDurationRounds() == 4,
              "the original timed scope, start and duration survive in both source buckets");
        const auto& e = *node->getEffect();
        CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, 3, 170} &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{4}),
              "the exact pair of sides, drain divisor and true damage are owned by the audited identity");
    }
}

struct Probe {
    int hp;
    int foe_hp;
    std::size_t from;
    Probe(const BattleContext& ctx, int target)
        : hp(pet(ctx, kOwner).hp()), foe_hp(ctx.seerRobot[kFoe].elfPets[target].hp()), from(ctx.tape_.samples().size()) {}
};

void check_drain(const BattleContext& ctx, const Probe& before, int target, int fixed_hits, int nominal, bool pink_ward = false) {
    fresh_decision(ctx);
    CHECK_EQ(ctx.on_stage[kFoe], target, "drain uses the genuine target slot");
    CHECK_EQ(pet(ctx, kOwner).hp(), std::min(kOwnerMax, before.hp + nominal), "actual healing follows the original nominal drain and cap");
    CHECK_EQ(pet(ctx, kFoe).hp(), before.foe_hp - fixed_hits * kDrain - (pink_ward ? 170 : 0),
             "all actual target HP loss reconciles to fixed hits or the true fallback");
    int fixed = 0, special = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::FIXED)) {
                CHECK_EQ(e.amount, kDrain, "a real drain uses one third of actual maximum HP");
                ++fixed;
            } else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::TRUE_DMG) && e.amount == 170,
                      "pink immunity causes the original real true-damage fallback, not red or pink");
                ++special;
            }
        }
    }
    CHECK_EQ(fixed, fixed_hits, "the original number of drain applications is observable");
    CHECK_EQ(special, pink_ward ? 1 : 0, "only a genuine pink ward yields true damage");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto fn = check_carrier(pet(ctx, kOwner).skills[0]);
    check_native(pet(ctx, kOwner).skills[1], 4, {static_cast<int>(NumericalPropertyIndex::SPEED), 100, 2});
    const int start = ctx.roundCount;
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const Probe before(ctx, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_drain(ctx, before, 0, 2, 2 * kDrain);
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "the real low-HP carrier spent a PP");
    CHECK_EQ(ctx.ability_levels[kOwner][0], 2, "the unchanged first-move 1283 sibling doubled the original stages");
    check_window(ctx, start, fn);
    return fn;
}

void test_window() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "the independent real cast created the same timed effect identity");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the true lower-HP doubled cast reached the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "both live nodes and the real low-HP double drain were copied");

    auto sibling = mother.clone();
    auto& other = sibling->context();
    CHECK(other.grant_immunity(kFoe, ImmunityType::PINK_DAMAGE, coverage_all(), 0, 1, 0, false) > 0,
          "a real data-only pink damage ward isolates the existing fallback in the alternate branch");
    const Probe warded(other, 0);
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::Skip);
    check_drain(other, warded, 0, 0, kDrain, true);
    parked.matches(root, "a ward in the sibling did not give the parked foe a new rule or change HP");
    parked.matches(replay, "a ward in the sibling did not change the unwarded replay");
    const Checkpoint sibling_parked(other);
    const auto both = [&](Action owner, Action foe, int target, int hits) {
        const Probe before(replay, target);
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner, 1);
        submit(*fork, kFoe, foe, target);
        check_drain(replay, before, target, hits, hits * kDrain);
        control.matches(direct.context(), "the fork did not advance the independent control");
        parked.matches(root, "the original low-HP double drain result remained parked");
        sibling_parked.matches(other, "the true-damage sibling remains isolated");
        submit(direct, kOwner, owner, 1);
        submit(direct, kFoe, foe, target);
        Checkpoint(direct.context()).matches(replay, "exact real drain damage, healing, PP, status, RNG and buckets agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(Action::Skip, Action::Skip, 0, 0);
    both(Action::SelectSkill, Action::ChoosePet, 1, 1);
    both(Action::SelectSkill, Action::Skip, 1, 1);
    CHECK(!live_tick(replay, kTimings[0]) && !live_tick(replay, kTimings[1]) && replay.roundCount == start + 4,
          "the original four-round drain window expires on schedule");
    both(Action::SelectSkill, Action::Skip, 1, 0);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
