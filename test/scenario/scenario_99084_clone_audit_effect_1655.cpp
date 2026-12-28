// Effect 1655: full real 27660 [191,1655,843]/[4,4,1,1,2,2].
// Its original round-end tick reduces and restores one point on each
// finite PP slot, with ordinary usage, zero/max caps and the -1 sentinel.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 27660;
constexpr int kBasic = 10037;
using Pp = std::array<int, 5>;
constexpr Pp kInitialOwn{2, 1, 0, 20, -1};
constexpr Pp kInitialFoe{5, 2, 1, 4, -1};

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3000);
    auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3000);
    for (std::size_t i = 0; i < kInitialOwn.size(); ++i) {
        owner.skills[i].pp = kInitialOwn[i];
        foe.skills[i].pp = kInitialFoe[i];
    }
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const BattleContext& ctx, int side) {
    Pp values{};
    for (std::size_t i = 0; i < values.size(); ++i) values[i] = pet(ctx, side).skills[i].pp;
    return values;
}

EffectFn check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit,
          "the actual 27660 DB carrier and its base behavior are unchanged");
    const auto& effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(effects.size(), 3u, "all three 27660 clauses are installed natively");
    const auto clause = [&](int i, int id, std::initializer_list<int> args) {
        const auto& e = effects[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  e.args.owned_int_args.size() == args.size() + 2 &&
                  std::equal(args.begin(), args.end(), e.args.owned_int_args.begin() + 2),
              "the complete true argument slice is present for " << id);
    };
    clause(0, 191, {4});
    clause(1, 1655, {4, 1, 1});
    clause(2, 843, {2, 2});
    return effects[1].effect.logic;
}

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    for (const auto& [key, node] : ctx.skills_effects.at(State::BATTLE_ROUND_END, kOwner)) {
        (void)key;
        if (node.getEffectId() == 1655 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
            node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_tick(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* node = live_tick(ctx);
    CHECK(node, "1655 clone materialized the live bidirectional PP node in skills_effects");
    CHECK(node->source_id_ == 1655 && node->scope_ == EffectScope::ON_STAGE && !node->once_ &&
              node->getRegisteredRound() == start && node->getDurationRounds() == 4,
          "the original live round-end window keeps its four-round lifetime");
    const auto& e = *node->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, 4, 1, 1} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5}),
          "the exact round, target and both PP directions are in the owned tagged tick");
}

void check_pp(const BattleContext& ctx, Pp expect_own, Pp expect_foe, bool tick, int own_slot, int foe_slot) {
    if (own_slot >= 0) --expect_own[own_slot];
    if (foe_slot >= 0) --expect_foe[foe_slot];
    if (tick) {
        for (std::size_t i = 0; i < expect_own.size(); ++i) {
            if (expect_own[i] >= 0) expect_own[i] = std::min(expect_own[i] + 1, pet(ctx, kOwner).skills[i].maxPP);
            if (expect_foe[i] >= 0) expect_foe[i] = std::max(expect_foe[i] - 1, 0);
        }
    }
    CHECK(pp(ctx, kOwner) == expect_own && pp(ctx, kFoe) == expect_foe,
          "real slot values account for both directions, original costs, clamping and unlimited PP");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto fn = check_carrier(pet(ctx, kOwner).skills[0]);
    const int start = ctx.roundCount;
    CHECK(pp(ctx, kOwner) == kInitialOwn && pp(ctx, kFoe) == kInitialFoe, "start with actual non-default PP on both sides");
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    check_pp(ctx, kInitialOwn, kInitialFoe, true, 0, -1);
    check_tick(ctx, start, fn);
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [](const RuleTicket& ticket) {
        return ticket.source_effect_id == 191 && ticket.target == kOwner;
    }), "the unchanged 191 sibling registered an actual rule ticket");
    CHECK(std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kOwner), [&](const auto& item) {
        const auto& node = item.second;
        return node.getEffectId() == 843 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
               node.valid_id_ == ctx.round_effect_valid_id[kOwner];
    }), "the unchanged 843 sibling registered a real live priority node");
    return fn;
}

void test_pp_window() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "independent play installed the same live node with two PP directions");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same-seed direct play completed the same cast-round debit and restoration");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, fn);
    parked.matches(replay, "the original PP and live window were copied together");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto before_switch = pp(other, kFoe);
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_tick(other) && pp(other, kFoe) == before_switch,
          "only the switched branch loses both directions of the on-stage PP tick");
    parked.matches(root, "the original PP and node stay parked after the sibling switches");
    parked.matches(replay, "the other fork kept its own PP and live node");
    const Checkpoint switched(other);

    const auto both = [&](int own_slot, int foe_slot, bool tick) {
        const Pp before_own = pp(replay, kOwner);
        const Pp before_foe = pp(replay, kFoe);
        const Checkpoint control(direct.context());
        const auto feed = [&](auto& battle) {
            submit(battle, kOwner, own_slot >= 0 ? Action::SelectSkill : Action::Skip, std::max(own_slot, 0));
            submit(battle, kFoe, foe_slot >= 0 ? Action::SelectSkill : Action::Skip, std::max(foe_slot, 0));
            fresh_decision(battle.context());
        };
        feed(*fork);
        check_pp(replay, before_own, before_foe, tick, own_slot, foe_slot);
        control.matches(direct.context(), "the fork did not advance the same-seed control");
        parked.matches(root, "none of the PP changes leaked to the original roster");
        switched.matches(other, "the switched branch stayed independent");
        feed(direct);
        Checkpoint(direct.context()).matches(replay, "same-seed PP charges, hits, statuses, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(1, 0, true);
    both(-1, -1, true);
    both(-1, -1, true);
    CHECK(replay.roundCount == start + 4 && !live_tick(replay), "the four-round window is inactive at its exclusive end");
    both(1, -1, false);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_pp_window();
}
