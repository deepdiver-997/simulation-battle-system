// Effect 826: full DB attack 30309 [826:2]. A real knockout and forced
// replacement leave both a typed battle flag and a live next-ROUND_START node
// at the next legal decision. A landed non-KO has the node but never the flag.
#include "clone_audit_stored_checkpoint.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kCarrier = 30309, kBasic = 10037;
constexpr int kEffect = 826, kCount = 2, kArmKey = 3056300;
constexpr int kHp = 4000, kLethalHp = 50;
constexpr unsigned kSeed = 1234u;
constexpr State kStart = State::BATTLE_ROUND_START;
constexpr auto kNodeKey = (std::uint64_t{kEffect} << 32) | kEffect;

std::array<SeerRobot, 2> fixture(bool knockout) {
    constexpr std::array moves{kCarrier, kBasic, kBasic, kBasic, kBasic};
    const auto owner = scenario::make_pet(1, "audit caster", moves, 200, 450, kHp);
    const auto ally = scenario::make_pet(2, "audit ally", moves, 170, 100, kHp);
    const auto target = scenario::make_pet(3, "audit opening target", moves, 100, 100,
                                          knockout ? kLethalHp : kHp);
    const auto replacement = scenario::make_pet(4, "audit replacement", moves, 90, 100, kHp);
    const auto alternate = scenario::make_pet(5, "audit alternate", moves, 80, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, ally, empty, empty, empty, empty}),
            SeerRobot({target, replacement, alternate, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* node_at(const BattleContext& ctx, State timing, int side) {
    const auto& nodes = ctx.skills_effects.at(timing, side);
    const auto it = nodes.find(kNodeKey);
    return it == nodes.end() ? nullptr : &it->second;
}

bool live_node(const BattleContext& ctx, State timing, int owner) {
    const auto* node = node_at(ctx, timing, owner);
    return node && !node->isExpired(ctx.roundCount) && node->valid_id_ == ctx.round_effect_valid_id[owner];
}

void check_node(const BattleContext& ctx, State timing, int owner, int start, EffectFn fn) {
    const auto* node = node_at(ctx, timing, owner);
    if (timing == kStart) {
        CHECK(node, "826 clone materialized the live next-round ROUND_START payload");
    } else {
        CHECK(node, "the real HIT registered both current-round death probes");
    }
    CHECK(node->owner() == owner && node->getTriggerState() == timing && node->source_id_ == kEffect &&
              node->getRegisteredRound() == start && node->getDurationRounds() == 1 &&
              node->valid_id_ == ctx.round_effect_valid_id[owner] && !node->isExpired(ctx.roundCount) &&
              node->isRoundEffect() && !node->isActionOneShot() && node->scope_ == EffectScope::ON_STAGE &&
              !node->once_, "the node preserves its original owner, timing, source, duration, scope and epoch");
    const auto& effect = *node->getEffect();
    const auto ints = timing == kStart ? std::vector{owner, kCount} : std::vector{owner};
    CHECK(effect.id == kEffect && effect.left_round == 1 && effect.logic == fn &&
              EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
              effect.args.owned_int_args == ints && effect.args.owned_vec_offsets == std::vector{0} &&
              effect.args.owned_vec_sizes == std::vector{static_cast<int>(ints.size())},
          "one audited registered identity dispatches distinct owned death-probe and consumption tags");
}

void check_arm(const BattleContext& ctx) {
    CHECK(battle_int_slot(ctx, kArmKey) == 1, "826 clone materialized the original typed int arm flag equal to 1");
    CHECK_EQ(ctx.plugin_storage.size(), 1u, "the original battle-global flag is the only stored state");
}

void no_arm(const BattleContext& ctx) {
    CHECK(!ctx.plugin_storage.contains(kArmKey), "the original arm key is absent, not a zero placeholder");
}

int anomaly_events(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) { return e.type == EventType::EVENT_ANOMALY_APPLIED; });
}

EffectFn opening(Source& game, bool knockout) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& cast = check_native(move, kEffect, {kCount});
    CHECK(move.id == kCarrier && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 95 &&
              move.must_hit && move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f &&
              move.effectBranches().size() == 1 && move.carryEffects.empty() && cast.args.owned_vec_sizes.empty(),
          "the sole DB HIT clause and original move stats are intact; the cast uses neither runtime tag");
    no_arm(ctx);
    CHECK(!node_at(ctx, kStart, kOwner), "no pending consumer before the original DB attack");
    const int round = ctx.roundCount;
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(game, kOwner, Action::SelectSkill);
    submit(game, kFoe, Action::Skip);
    CHECK_EQ(move.pp, pp - 1, "the actual full carrier spent one PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kCarrier;
    }), 1, "the real DB attack was used exactly once");
    const int damage = (knockout ? kLethalHp : kHp) - ctx.seerRobot[kFoe].elfPets[0].hp();
    CHECK(damage > 0 && (knockout ? damage == kLethalHp : damage < kHp), "the unmodified attack really hit and only the low-HP target died");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL);
    }), 1, "the HP loss came from the actual owner-attributed red attack");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) { return e.type == EventType::EVENT_DEATH; }),
             int(knockout), "one real death only in the KO fixture");
    if (knockout) {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.current_player_id_ == kFoe &&
                  ctx.roundCount == round && !ctx.finish_flag && ctx.on_stage[kFoe] == 0 &&
                  ctx.last_damage_actor[kFoe][0] == kOwner, "the fallen slot still awaits the real forced replacement");
        CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_DEATH && e.actor == kOwner && e.target == kFoe && e.slot == 0 &&
                   e.cause == static_cast<int>(DefeatCause::DAMAGE) &&
                   e.state == static_cast<int>(State::BATTLE_FIRST_MOVER_DEATH);
        }), 1, "the first-mover death funnel credited the exact slot to the caster");
        check_arm(ctx);
        check_node(ctx, State::BATTLE_FIRST_MOVER_DEATH, kOwner, round, cast.logic);
        check_node(ctx, State::BATTLE_SECOND_MOVER_DEATH, kOwner, round, cast.logic);
        submit(game, kFoe, Action::ChoosePet, 1);
        CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kFoe &&
                   e.switch_cause == static_cast<int>(SwitchCause::DEATH);
        }), 1, "the replacement really entered through the death-switch path");
        CHECK_EQ(ctx.on_stage[kFoe], 1, "the selected live replacement is now on stage");
        CHECK_EQ(pet(ctx, kFoe).hp(), kHp, "the replacement was not hit by the previous attack");
        check_arm(ctx);
    } else {
        CHECK_EQ(ctx.on_stage[kFoe], 0, "the non-KO target stayed on stage");
        no_arm(ctx);
    }
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "clone only at the next fresh legal decision, before ROUND_START");
    CHECK_EQ(anomaly_events(ctx, from), 0, "there was no same-round or death-switch anomaly payload");
    CHECK(!live_node(ctx, State::BATTLE_FIRST_MOVER_DEATH, kOwner) &&
              !live_node(ctx, State::BATTLE_SECOND_MOVER_DEATH, kOwner), "neither old death probe is still live");
    check_node(ctx, kStart, kOwner, round + 1, cast.logic);
    return cast.logic;
}

struct Draws final : ChanceResolver {
    std::vector<ChancePick> picks;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "the observer must not force any chance outcome");
        return 0;
    }
    void record_sample(const ChancePoint& point, int outcome) override {
        if (point.kind == ChanceSiteKind::Engine && point.rule_id == static_cast<int>(EngineChanceRule::RandomAnomaly)) {
            picks.push_back({point, outcome});
        }
    }
};

std::vector<int> advance(auto& game, bool armed, int actor = kOwner, bool alternate = false) {
    auto& ctx = game.context();
    fresh_decision(ctx);
    const int round = ctx.roundCount;
    const int target = 1 - actor;
    const int slot = alternate ? 2 : ctx.on_stage[target];
    const auto from = ctx.tape_.samples().size();
    const auto rng_before = ctx.rng().draw_count();
    Draws draws;
    ctx.binary_chance_replay.emplace().weighted_resolver = &draws;
    submit(game, kOwner, Action::Skip);
    submit(game, kFoe, alternate ? Action::ChoosePet : Action::Skip, alternate ? 2 : 0);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the legal follow-up executed exactly one turn");
    CHECK_EQ(ctx.on_stage[target], slot, "the expected target is active at the follow-up");
    no_arm(ctx);
    CHECK(!live_node(ctx, kStart, actor), "the one-round consumer is no longer live after its original timing");
    CHECK_EQ(draws.picks.size(), armed ? kCount : 0, "only the KO arm spends the two natural, ungated anomaly pool draws");
    if (armed) CHECK(ctx.rng().draw_count() >= rng_before + kCount, "the two outcomes consumed actual RNG tickets");
    std::vector<int> ids;
    auto pool = anomaly_pool_all();
    for (std::size_t i = 0; i < draws.picks.size(); ++i) {
        const auto& [point, picked] = draws.picks[i];
        std::vector<ChanceOption> expected;
        for (auto it = pool.begin() + i; it != pool.end(); ++it) expected.push_back({*it, 1});
        CHECK(point.actor == actor && point.target == target && point.round == round && point.state == kStart &&
                  point.subsite_id == 1 && point.draw == ChanceDraw::LegacyModulo && !point.range &&
                  point.options == expected, "each real draw comes from the original shrinking pool at ROUND_START");
        const auto it = std::find(pool.begin() + i, pool.end(), picked);
        CHECK(it != pool.end(), "the naturally selected abnormality has not been drawn already");
        std::iter_swap(pool.begin() + i, it);
        ids.push_back(picked);
    }
    std::vector<int> applied;
    const auto& samples = ctx.tape_.samples();
    for (std::size_t i = from; i < samples.size(); ++i) {
        for (const auto& e : samples[i].events) {
            if (e.type != EventType::EVENT_ANOMALY_APPLIED) continue;
            CHECK(samples[i].state == static_cast<int>(kStart) && samples[i].round == round &&
                      samples[i].pet_slot[target] == slot && e.actor == actor && e.target == target,
                  "abnormalities landed only at next-round start on the actual active target");
            applied.push_back(e.amount);
        }
    }
    CHECK(applied == ids, "the exact sampled, distinct abnormalities actually landed in draw order");
    if (armed) {
        int live = 0;
        for (int id = 0; id < kOfficialAbnormalStatusSlotCount; ++id) {
            if (!ctx.has_active_abnormal_status(target, id)) continue;
            CHECK(std::find(ids.begin(), ids.end(), id) != ids.end(),
                  "no unsampled abnormality appeared during the triggering turn");
            ++live;
        }
        CHECK(live > 0, "the seeded payload leaves a genuinely live abnormality after the turn");
    }
    return ids;
}

struct Snapshot {
    StoredCheckpoint state;
    decltype(BattleContext::abnormal_status_end_round) timers;
    explicit Snapshot(const BattleContext& ctx) : state(ctx), timers(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx, const char* label) const {
        state.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers, label << ": exact raw abnormality timers differ");
    }
};

void test_clone() {
    Source no_ko(fixture(false), kSeed);
    opening(no_ko, false);
    advance(no_ko, false);

    Source mother(fixture(true), kSeed), direct(fixture(true), kSeed);
    const auto fn = opening(mother, true);
    CHECK(opening(direct, true) == fn, "independent straight play used the same real audited skill");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Snapshot parked(root);
    parked.matches(direct.context(), "two real games agree after knockout and replacement");
    const auto key = std::to_string(static_cast<int>(kStart)) + "_p" + std::to_string(kOwner);
    const auto& effects = parked.state.state.at("skillEffects").at(key).at("effects");
    CHECK_EQ(std::ranges::count_if(effects, [&](const auto& e) {
        return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("registeredRound") == start &&
               e.at("duration") == 1 && e.at("isExpired") == false && e.at("invalidated") == false;
    }), 1, "fullstate shows the exact live 826 ROUND_START node");

    // MUT: omit either plugin_storage or skills_effects only while materializing this fork;
    // successful clone admission precedes the two specific field assertions below.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_arm(replay);
    check_node(replay, kStart, kOwner, start, fn);
    parked.matches(replay, "the branch retains the original armed checkpoint");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto alternate_draws = advance(*sibling, true, kOwner, true);
    const Snapshot switched(other);
    parked.matches(root, "the sibling consumed only its own arm on its actual switched target");
    parked.matches(replay, "the alternate target did not change the main replay");
    parked.matches(direct.context(), "the sibling did not advance the independent control");

    const auto picks = advance(*fork, true);
    CHECK(picks == alternate_draws && replay.on_stage[kFoe] == 1 && other.on_stage[kFoe] == 2,
          "both forks sample from the same RNG checkpoint but affect their different actual pets");
    parked.matches(direct.context(), "replay did not consume the independently played arm");
    CHECK(advance(direct, true) == picks, "independent same-seed play chose the exact same two real abnormalities");
    Snapshot(direct.context()).matches(replay, "RNG, tape, live state and raw timers agree after consumption");
    advance(*fork, false);
    advance(direct, false);
    Snapshot(direct.context()).matches(replay, "the follow-up does not reroll or reapply the payload");
    parked.matches(root, "neither cloned continuation changed the original arm or node");
    switched.matches(other, "the alternate branch and its status effects stayed independent");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
}
