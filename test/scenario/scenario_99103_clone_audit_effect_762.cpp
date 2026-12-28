// Effect 762: complete 24252 [762,4,4] restores 50% of actual missing
// HP at the original round-reduction point, even on a no-use turn.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 24252;
constexpr int kBasic = 10037;
constexpr int kMax = 3000;
constexpr int kMissing = 801;
constexpr auto kTiming = State::BATTLE_ROUND_REDUCTION_ALL_ROUND_MINUS;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 160, 100, kMax);
    owner.hp() -= kMissing;
    reserve.hp() -= 500;
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

EffectFn carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100,
          "the whole real 24252 carrier retains its attributes");
    const auto& effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(effects.size(), 3u, "the original heal and both positive stage clauses remain installed");
    const auto clause = [&](int i, int id, std::initializer_list<int> args) {
        const auto& e = effects[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  e.args.owned_int_args.size() == args.size() + 2 &&
                  std::equal(args.begin(), args.end(), e.args.owned_int_args.begin() + 2),
              "all original DB arguments are owned for clause " << id);
    };
    clause(0, 762, {2, 50});
    clause(1, 4, {1, 100, 1});
    clause(2, 4, {3, 100, 1});
    return effects[0].effect.logic;
}

const ContinuousEffect* live_node(const BattleContext& ctx) {
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        (void)key;
        if (node.getEffectId() == 762 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
            node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_tick(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* node = live_node(ctx);
    CHECK(node, "762 clone materialized the original missing-HP regeneration tick");
    CHECK(node->getRegisteredRound() == start && node->getDurationRounds() == 2 && node->source_id_ == 762 &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_, "original timing, duration and scope are unchanged");
    const auto& e = *node->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, 50} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{3}), "the original sides and percent are owned by the registered native identity");
}

void check_heal(const BattleContext& ctx, std::size_t from, int before, int expected) {
    CHECK_EQ(pet(ctx, kOwner).hp(), before + expected, "authoritative HP gains the truncated half of actual missing HP");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], expected, "the real actual-heal ledger matches the missing-HP tick");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_HEAL_RESTORED || e.target != kOwner) return false;
        CHECK(e.amount == expected && e.state == static_cast<int>(kTiming), "the actual heal uses the reduction timing and exact amount");
        return true;
    }), expected > 0 ? 1 : 0, "only a live present tick produces a real healing event");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto fn = carrier(pet(ctx, kOwner).skills[0]);
    const int start = ctx.roundCount;
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "the genuine three-clause move spent PP");
    CHECK(ctx.ability_levels[kOwner][1] == 1 && ctx.ability_levels[kOwner][3] == 1,
          "both genuinely assembled 4 clauses actually raised their respective stages");
    check_heal(ctx, from, kMax - kMissing, 400);
    check_tick(ctx, start, fn);
    return fn;
}

void test_heal_window() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "the actual first periodic heal and live next tick agree with direct play");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same-seed cast reached the same post-reduction decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, fn);
    parked.matches(replay, "the original live regeneration and real boosts survived materialization");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto from = other.tape_.samples().size();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_node(other), "only the other fork switched and invalidated its own live tick");
    check_heal(other, from, kMax - 500, 0);
    parked.matches(root, "sibling switch did not remove the source's live tick");
    parked.matches(replay, "sibling switch did not remove replay's live tick");
    const Checkpoint switched(other);

    for (int healed : {200, 0}) {
        const int before = pet(replay, kOwner).hp();
        const auto begin = replay.tape_.samples().size();
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, Action::Skip);
        fresh_decision(replay);
        control.matches(direct.context(), "live replay ticks do not advance independent play");
        parked.matches(root, "the parked source retained the original HP and live payload");
        switched.matches(other, "the wounded unhealed reserve remained independent");
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "the genuine periodic heal and later expiry match direct HP, PP, stages, RNG and buckets");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        check_heal(replay, begin, before, healed);
        CHECK(!live_node(replay), "after two covered rounds the next decision has no live regeneration");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_heal_window();
}
