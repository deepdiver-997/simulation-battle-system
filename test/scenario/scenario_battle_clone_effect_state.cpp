// Clone regressions using real moves plugins without assembling DB-backed skills.
// 1121 (j_pink_reduce_selfgate.cpp): independent, partially spent pink counters.
// 408 (round_window.cpp): refresh only one fork's flat reduction window.
// 1300 (tianqi_dijun_skills.cpp): refresh the red pipeline and TEAM watcher window
// together; compare RNG and anomalies across forks, after source destruction and
// through an active pet switch. Also exercise generic watcher copy admission
// and chance capture through a real switch event and nested pink damage pipeline.
#include <effects/effect.h>
#include <fsm/battle_clone.h>
#include <fsm/chance_dispatch.h>
#include <primitives/battle_primitives.h>
#include <plugin/core_api.h>

#include <array>
#include <climits>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "chance_probe_mode.h"
#include "scenario_harness.h"

namespace {
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kIncoming = 200;
constexpr int kPinkReduce = 1121;
constexpr int kFlatReduce = 408;
constexpr int kPrisonGuard = 1300;

void check_decision(const BattleContext& ctx) {
    CHECK(ctx.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT &&
              ctx.need_input() && !ctx.finish_flag &&
              !ctx.operation_collected[kOwner] && !ctx.operation_collected[kFoe],
          "FSM is waiting at a fresh round decision");
}

ElfPet plain_pet(int id) {
    const Skills blank(Skills::EmptyPetTag{});
    const std::array<Skills, 5> skills{blank, blank, blank, blank, blank};
    constexpr int hp = 500;
    numerical_properties stats{};
    stats[NumericalPropertyIndex::HP] = hp;
    stats[NumericalPropertyIndex::SPEED] = 100;
    return ElfPet(id, "clone fixture", {0, 0}, Gender::NONE, {}, {},
                  stats, hp, 0, false, skills);
}

// This private, synchronous controller serves exactly one source. Its callbacks
// are no-ops and the test thread is its sole user, so no I/O or callback can race
// a clone, even outside the context's run_mutex.
class SourceBattle {
    struct Control final : scenario::StubControlBlock, BattleCloneControl {
        const BattleContext* bound_context = nullptr;
        const BattleFsm* bound_fsm = nullptr;

        bool clone_source_certified(const BattleContext& ctx,
                                    const BattleFsm& fsm) const noexcept override {
            return bound_context == &ctx && bound_fsm == &fsm &&
                   ctx.control_block_ == this && ctx.m_fsm == &fsm;
        }
    };

    Control control_;
    BattleFsm fsm_{false};
    SeerRobot robots_[2]{SeerRobot(scenario::make_party(plain_pet(1))),
                         SeerRobot(scenario::make_party(plain_pet(2)))};
    BattleContext context_{&control_, robots_, false, 1234u};

public:
    SourceBattle() {
        control_.bound_context = &context_;
        control_.bound_fsm = &fsm_;
        fsm_.run(&context_);
        check_decision(context_);
    }

    BattleContext& context() { return context_; }

    void skip(int side) {
        const int packet[] = {side, static_cast<int>(BattleFsm::ActionType::NONE), 0, 0};
        const auto* bytes = reinterpret_cast<const char*>(packet);
        context_.m_buffer.assign(bytes, bytes + sizeof(packet));
        context_.is_empty = false;
        fsm_.run(&context_);
    }

    std::unique_ptr<BattleCloneBranch> try_clone(std::string& error) {
        std::lock_guard<std::mutex> lock(context_.run_mutex);
        return BattleClone::owned_at_decision(context_, error);
    }

    std::unique_ptr<BattleCloneBranch> clone() {
        check_decision(context_);
        std::string error;
        std::unique_ptr<BattleCloneBranch> branch;
        {
            std::lock_guard<std::mutex> lock(context_.run_mutex);
            branch = BattleClone::owned_at_decision(context_, error);
        }
        CHECK(branch != nullptr, error);
        check_decision(branch->context());
        CHECK(&branch->fsm() != &fsm_ && branch->context().m_fsm == &branch->fsm() &&
                  branch->context().control_block_ != &control_,
              "branch owns an independent FSM and controller");
        const BattleCloneResult result = branch->run();
        CHECK(result.ok, result.error);
        check_decision(branch->context());
        CHECK_EQ(branch->context().roundCount, context_.roundCount,
                 "running an input wait does not advance the cloned round");
        return branch;
    }
};

void cast(EffectFn effect, BattleContext& ctx, int count_or_rounds, int reduction) {
    const EffectArgs args({kOwner, kFoe, count_or_rounds, reduction});
    CHECK(effect(&ctx, args) == EffectResult::kOk, "moves plugin effect failed");
}

int probe_pink(BattleContext& ctx, PinkDamageTier tier = PinkDamageTier::FIXED) {
    auto& pink = ctx.resolvedPink;
    const auto saved = pink;
    pink = {};
    pink.actor = kFoe;
    pink.target = kOwner;
    pink.tier = tier;
    pink.raw = pink.final = kIncoming;
    ctx.pink_damage_pipeline_.run(&ctx, kFoe, kOwner);
    const int result = pink.final;
    pink = saved;
    return result;
}

void check_pink(BattleContext& ctx, int expected, const char* message,
                PinkDamageTier tier = PinkDamageTier::FIXED) {
    CHECK_EQ(probe_pink(ctx, tier), expected, message);
}

int probe_red(BattleContext& ctx, DamagePhase phase = DamagePhase::REDUCE_FLAT,
              int incoming = kIncoming) {
    auto& red = ctx.resolvedDamage;
    const auto saved = red;
    red = {};
    red.attackerId = kFoe;
    red.defenderId = kOwner;
    red.isRed = true;
    red.final = incoming;
    ctx.damage_pipeline_.run(&ctx, kFoe, kOwner, DamagePipeline::phase_bit(phase));
    const int result = red.final;
    red = saved;
    return result;
}

void deliver_event(BattleContext& ctx, const BattleEvent& event) {
    ctx.event_center_.emit(event);
    ctx.event_center_.drain(&ctx, ctx.roundCount, ctx.watcher_valid_id);
}

void skip_round(BattleCloneBranch& branch) {
    const int round = branch.context().roundCount;
    for (int side : {kOwner, kFoe}) {
        const BattleCloneResult result = branch.submit(side, BattleCloneAction::Skip);
        CHECK(result.ok, result.error);
    }
    check_decision(branch.context());
    CHECK_EQ(branch.context().roundCount, round + 1, "two skips advance exactly one round");
}

struct ForceOption final : ChanceResolver {
    ChancePoint seen;
    int id = -1;
    int calls = 0;

    int choose(const ChancePoint& point) override {
        ++calls;
        seen = point;
        return id;
    }
};

int sample_fixture_ticket(BattleContext& ctx) {
    // The modulo width exceeds every raw ticket, including zero and INT_MAX - 1.
    return ctx.sample_legacy_range(0, INT_MAX - 1, ChanceSingleton::ConsumeDraw);
}

void test_weighted_draws() {
    SourceBattle source;
    auto& ctx = source.context();
    ChancePoint site{};
    const std::vector<ChanceOption> options{{81, 20}, {66, 0}, {7, 30}, {42, 50}};
    // These 100 MINSTD seeds exercise every residue, including both sides of
    // each boundary. Compare actual IDs per draw, not just bucket frequencies.
    for (unsigned seed = 1; seed <= 100; ++seed) {
        SbsRng legacy(seed);
        const int ticket = legacy.next() % 100;
        ctx.seed_rng(seed);
        const int id = ctx.choose_weighted(options, site);
        CHECK_EQ(id, ticket < 20 ? 81 : ticket < 50 ? 7 : 42, "weighted legacy interval at seed " << seed);
        CHECK_EQ(ctx.rng().state(), legacy.state(), "natural weighted draw consumes exactly once");

        ctx.seed_rng(seed);
        const bool hit = ctx.roll_binary_percent(30, site);
        CHECK_EQ(hit, ticket < 30, "binary success is the low interval at seed " << seed);
        CHECK_EQ(ctx.rng().state(), legacy.state(), "intermediate binary percent consumes exactly once");
    }

    ForceOption force;
    ctx.binary_chance_replay.emplace().weighted_resolver = &force;
    auto legacy = ctx.rng();
    for (int enabled_id : {81, 7, 42}) {
        force.id = enabled_id;
        const int id = ctx.choose_weighted(options, site);
        CHECK(force.seen.options == options, "point identity retains every ID and weight in order, including zero");
        CHECK_EQ(id, enabled_id, "resolver returns a stable ID, not an ordinal");
        legacy.next();
        CHECK_EQ(ctx.rng().state(), legacy.state(), "forcing any valid outcome consumes exactly once");
    }
    CHECK_EQ(force.calls, 3, "each nondeterministic draw reaches the resolver");
    CHECK_EQ(ctx.binary_chance_replay->classified_draws, 3u, "every forced draw is classified");

    const std::array one{ChanceOption{8, 0}, ChanceOption{73, 9}};
    CHECK_EQ(ctx.choose_weighted(one, site), 73, "singleton returns its ID");
    CHECK(!ctx.roll_binary_percent(0, site) && ctx.roll_binary_percent(100, site),
          "0% fails and 100% succeeds without enumerating outcomes");
    CHECK_EQ(ctx.rng().state(), legacy.state(), "deterministic choices normally consume no draw");
    CHECK_EQ(ctx.choose_weighted(one, site, ChanceSingleton::ConsumeDraw), 73, "legacy singleton still returns its ID");
    legacy.next();
    CHECK_EQ(ctx.rng().state(), legacy.state(), "legacy singleton consumes exactly one draw");
    CHECK_EQ(ctx.binary_chance_replay->classified_draws, 4u, "only the legacy singleton adds one draw");
    CHECK_EQ(ctx.binary_chance_replay->sampled_draws, 0u, "semantic choices are not sample-only draws");
    CHECK_EQ(force.calls, 3, "deterministic choices never ask the resolver");

    const std::vector<ChanceOption> binary{{1, 30}, {0, 70}};
    for (int id : {0, 1}) {
        force.id = id;
        const bool hit = ctx.roll_binary_percent(30, site);
        CHECK_EQ(hit, id, "binary replay honors the forced success/failure ID");
        CHECK(force.seen.options == binary, "binary options retain the legacy success-first interval order");
        legacy.next();
        CHECK_EQ(ctx.rng().state(), legacy.state(), "forced binary roll advances once");
    }

    const auto reject = [&](std::span<const ChanceOption> invalid) {
        const int calls = force.calls;
        try {
            ctx.choose_weighted(invalid, site, ChanceSingleton::ConsumeDraw);
            CHECK(false, "invalid distribution accepted");
        } catch (const std::invalid_argument&) {
            CHECK_EQ(ctx.rng().state(), legacy.state(), "invalid distribution cannot advance the stream");
            CHECK_EQ(force.calls, calls, "invalid distribution cannot reach the resolver");
        }
    };
    reject({});
    reject(std::array{ChanceOption{42, 0}, ChanceOption{81, 0}});
    reject(std::array{ChanceOption{42, 1}, ChanceOption{42, 2}});
    constexpr std::uint32_t max_total = 2147483646u; // size of the ordinary MINSTD cycle
    reject(std::array{ChanceOption{42, max_total}, ChanceOption{81, 1}});
    const std::array at_limit{ChanceOption{42, max_total - 1}, ChanceOption{81, 1}};
    force.id = 81;
    const int at_limit_id = ctx.choose_weighted(at_limit, site);
    CHECK_EQ(at_limit_id, 81, "the maximum total is accepted");
    legacy.next();
    CHECK_EQ(ctx.rng().state(), legacy.state(), "a valid draw at the limit advances once");
    for (int invalid_id : {0, 66}) { // ordinal masquerading as an ID, and a disabled ID
        force.id = invalid_id;
        try {
            ctx.choose_weighted(options, site);
            CHECK(false, "invalid forced ID accepted");
        } catch (const BinaryChanceMismatch&) {
            CHECK_EQ(ctx.rng().state(), legacy.state(), "rejecting a forced ID cannot consume a draw");
        }
    }
    ctx.binary_chance_replay.reset();

    // This seed first produces 2147483646, outside the last complete group of 100.
    // A new rule rejects it; the legacy bool must still use that very first draw.
    constexpr unsigned tail_seed = 739806647;
    SbsRng reference(tail_seed);
    const int tail = reference.next();
    const auto one_draw = reference.state();
    const int accepted = reference.next() % 100;
    const int calls_before_sample = force.calls;
    auto& sampling = ctx.binary_chance_replay.emplace();
    sampling.weighted_resolver = &force;
    const auto draws_before_sample = ctx.rng().draw_count();
    ctx.seed_rng(tail_seed);
    CHECK(!ctx.sample_percent(0) && ctx.sample_percent(100), "sample endpoints do not draw");
    CHECK_EQ(ctx.sample_percent(45), tail % 100 < 45, "legacy sample keeps tail ticket");
    CHECK_EQ(ctx.rng().state(), one_draw, "legacy still consumes one draw");
    ctx.seed_rng(tail_seed);
    CHECK_EQ(ctx.sample_weighted(options), accepted < 20 ? 81 : accepted < 50 ? 7 : 42,
             "general weighted sample rejects partial groups");
    CHECK_EQ(ctx.rng().state(), reference.state(), "natural draw consumed the rejected ticket");
    CHECK_EQ(ctx.sample_weighted(one), 73, "sample singleton normally consumes no draw");
    CHECK_EQ(ctx.sample_weighted(one, ChanceSingleton::ConsumeDraw), 73, "sample singleton can preserve a draw");

    for (unsigned seed : {tail_seed, static_cast<unsigned>(INT_MAX)}) {
        ctx.seed_rng(seed);
        auto oracle = ctx.rng();
        const int raw = oracle.next();
        CHECK_EQ(raw, seed == tail_seed ? INT_MAX - 1 : 0, "test covers both raw ticket endpoints");
        CHECK_EQ(sample_fixture_ticket(ctx), raw, "full legacy range preserves the raw ticket mapping");
        CHECK_EQ(ctx.rng().state(), oracle.state(), "full legacy range advances the stream identically");
    }
    CHECK_EQ(sampling.classified_draws, 0u, "explicit samples carry no semantic identity");
    CHECK_EQ(sampling.sampled_draws, 6u, "count rejected, accepted, singleton and full-width sample tickets");
    CHECK_EQ(ctx.rng().draw_count() - draws_before_sample, sampling.sampled_draws, "every sample ticket is counted");
    CHECK_EQ(force.calls, calls_before_sample, "explicit samples bypass the replay resolver");

    ctx.seed_rng(tail_seed);
    ctx.binary_chance_replay.emplace().weighted_resolver = &force;
    force.id = 81;
    CHECK_EQ(ctx.choose_weighted(options, site), 81, "override after matching natural draw count");
    CHECK_EQ(ctx.rng().state(), reference.state(), "forced path consumes rejected tickets too");

    struct SampleOnly final : ChanceResolver {
        std::vector<ChancePick> seen;
        bool should_enumerate(const ChancePoint&) const override { return false; }
        int choose(const ChancePoint&) override { throw std::logic_error("sampled site was expanded"); }
        void record_sample(const ChancePoint& p, int outcome) override { seen.push_back({p, outcome}); }
    } sampler;
    ctx.binary_chance_replay->weighted_resolver = &sampler;
    ctx.seed_rng(tail_seed);
    const int sampled = ctx.choose_weighted(options, site);
    CHECK_EQ(sampled, accepted < 20 ? 81 : accepted < 50 ? 7 : 42, "record the accepted weighted ticket's ID");
    CHECK_EQ(ctx.rng().state(), reference.state(), "recording a weighted sample draws no extra ticket");
    ctx.seed_rng(tail_seed);
    const bool sampled_hit = ctx.roll_binary_percent(45, site);
    CHECK_EQ(sampled_hit, tail % 100 < 45, "recorded legacy sample keeps the original ticket");
    CHECK_EQ(ctx.rng().state(), one_draw, "recording a legacy sample draws exactly once");
    CHECK(sampler.seen.size() == 2 && sampler.seen[0].point.options == options &&
              sampler.seen[0].outcome == sampled && sampler.seen[1].outcome == int(sampled_hit),
          "sample reports carry the actual outcomes in execution order");
    ctx.binary_chance_replay.reset();
}

enum class CallbackReplayMode { Force, PropagateMismatch, SwallowMismatch };
enum CallbackSubsite { kSwapSample, kPinkChoice, kSecondMismatch };
constexpr std::array kCallbackOptions{ChanceOption{13, 50}, ChanceOption{31, 0}, ChanceOption{29, 50}};
constexpr const char* kPinkMismatch = "pink pipeline chance mismatch";

int draw_callback_chance(BattleContext& ctx, CallbackSubsite subsite) {
    // These are weighted fixture subsites, not registered game effect IDs.
    ChancePoint site{.actor = kOwner, .target = kFoe, .subsite_id = subsite};
    return ctx.choose_weighted(kCallbackOptions, site);
}

struct CallbackResolver final : ChanceResolver {
    explicit CallbackResolver(CallbackReplayMode mode) : mode(mode) {}
    CallbackReplayMode mode;
    std::vector<ChancePoint> seen;
    int sampled = -1;

    bool should_enumerate(const ChancePoint& point) const override {
        return point.subsite_id != kSwapSample;
    }
    void record_sample(const ChancePoint& point, int id) override {
        seen.push_back(point);
        sampled = id;
    }
    int choose(const ChancePoint& point) override {
        seen.push_back(point);
        if (point.subsite_id == kSecondMismatch) throw BinaryChanceMismatch("later mismatch");
        if (mode != CallbackReplayMode::Force) throw BinaryChanceMismatch(kPinkMismatch);
        return kCallbackOptions.front().id;
    }
};

void test_callback_chance_replay() {
    for (auto mode : {CallbackReplayMode::Force, CallbackReplayMode::PropagateMismatch,
                      CallbackReplayMode::SwallowMismatch}) {
        SourceBattle source;
        auto& root = source.context();
        // First ticket is in the rejected tail of the weight-100 distribution.
        root.seed_rng(739806647u);
        root.register_pink_damage_effect(
            PinkDamagePhase::AMP, kFoe,
            [](BattleContext* ctx, int) {
                ctx->resolvedPink.final += draw_callback_chance(*ctx, kPinkChoice);
            },
            EffectScope::ON_STAGE, BattleCallbackCopy::Audited);
        root.event_center_.register_watcher(
            EventType::EVENT_SWAP, kFoe, root.roundCount, 0, true,
            [mode](BattleContext* ctx, const BattleEvent& event) {
                CHECK(event.actor == kOwner && event.target == kFoe, "FSM delivers the active swap");
                const int amount = draw_callback_chance(*ctx, kSwapSample);
                try {
                    deal_pink_damage(ctx, kFoe, amount, DamageKind::FIXED, kOwner);
                } catch (const BinaryChanceMismatch&) {
                    if (mode != CallbackReplayMode::SwallowMismatch) throw;
                    // A second caught failure must not replace the first fault.
                    try {
                        (void)draw_callback_chance(*ctx, kSecondMismatch);
                    } catch (const BinaryChanceMismatch&) {
                    }
                    return;
                }
                (void)sample_fixture_ticket(*ctx); // Intentional sample; no replay site.
            },
            WatcherScope::ON_STAGE, root.watcher_valid_id[kFoe], 0, BattleCallbackCopy::Audited);

        CallbackResolver resolver(mode);
        auto branch = source.clone();
        auto& fork = branch->context();
        auto& replay = fork.binary_chance_replay.emplace();
        replay.weighted_resolver = &resolver;
        auto reference = root.rng();
        const auto start_draws = reference.draw_count();
        const int hp_before = fork.getPet(kFoe).hp();
        const int next_slot = (root.on_stage[kOwner] + 1) % 6;
        bool propagated = false;
        try {
            const auto result = branch->submit(kOwner, BattleCloneAction::ChoosePet, next_slot);
            CHECK(result.ok, result.error);
        } catch (const BinaryChanceMismatch& error) {
            propagated = true;
            CHECK(std::string(error.what()) == kPinkMismatch, "nested mismatch reaches the branch caller");
        }
        CHECK_EQ(propagated, mode == CallbackReplayMode::PropagateMismatch,
                 "the callback, not the FSM, decides whether the mismatch is caught");
        CHECK_EQ(fork.on_stage[kOwner], next_slot, "real branch input performed the switch");
        if (!propagated) {
            CHECK(fork.need_input() && fork.operation_collected[kOwner] && !fork.operation_collected[kFoe],
                  "a successful submit looks like an ordinary partial decision even after a caught mismatch");
        }
        CHECK_EQ(resolver.seen.size(), mode == CallbackReplayMode::SwallowMismatch ? 3u : 2u,
                 "watcher and nested pipeline reached the replay resolver in one input");
        const std::vector<ChanceOption> options(kCallbackOptions.begin(), kCallbackOptions.end());
        for (int i : {kSwapSample, kPinkChoice}) {
            const auto& point = resolver.seen[i];
            CHECK(point.kind == ChanceSiteKind::Weighted && point.subsite_id == i &&
                      point.state == State::OPERATION_CHOOSE_SKILL_MEDICAMENT &&
                      point.actor == kOwner && point.target == kFoe && point.round == root.roundCount &&
                      point.options == options,
                  "callback chance point retains identity, options and FSM decision context");
        }
        CHECK_EQ(resolver.sampled, kCallbackOptions.front().id, "watcher records the natural stable ID");
        reference.next(); // Rejected tail ticket.
        reference.next(); // Accepted watcher sample.
        if (mode == CallbackReplayMode::Force) {
            reference.next(); // Forced pipeline choice still advances the natural stream.
            reference.next(); // Intentional callback sample.
            CHECK(!replay.control_error, "successful replay did not latch a control exception");
            CHECK_EQ(fork.getPet(kFoe).hp(), hp_before - resolver.sampled - kCallbackOptions.front().id,
                     "forced pipeline outcome changed the actual HP delta");
            CHECK_EQ(replay.classified_draws, 3u, "classify both watcher tickets and the pipeline ticket");
            CHECK_EQ(replay.sampled_draws, 1u, "count the sample-only callback ticket");
        } else {
            CHECK(replay.control_error, "latch the mismatch even if the watcher swallowed it");
            try {
                std::rethrow_exception(replay.control_error);
            } catch (const BinaryChanceMismatch& error) {
                CHECK(std::string(error.what()) == kPinkMismatch, "latch retains the first control mismatch");
            }
            CHECK_EQ(fork.getPet(kFoe).hp(), hp_before, "pipeline mismatch aborted pink damage settlement");
            CHECK_EQ(replay.classified_draws, 2u, "rejected decisions add no RNG draws");
            CHECK_EQ(replay.sampled_draws, 0u, "the mismatch skips the sample-only callback ticket");
        }
        CHECK_EQ(fork.rng().draw_count() - start_draws, replay.classified_draws + replay.sampled_draws,
                 "all callback draws are accounted for");
        CHECK_EQ(fork.rng().state(), reference.state(), "callback replay retains the natural RNG stream");
        CHECK_EQ(fork.rng().draw_count(), reference.draw_count(), "every consumed callback ticket was counted");
        fork.binary_chance_replay.reset();
        check_decision(root);
        CHECK(!root.binary_chance_replay && root.rng().draw_count() == start_draws &&
                  root.getPet(kFoe).hp() == hp_before,
              "replay and callback mutations are confined to the fork");
    }
}

void test_forced_expel_choices() {
    SourceBattle source;
    auto& root = source.context();
    CHECK_EQ(root.on_stage[kOwner], 0, "expel fixture starts in slot 0");
    // Eliminate the unrelated speed tie draw. Only slots 2, 4 and 5 are legal:
    // slot 1 is alive but locked and slot 3 is dead but unlocked (8740 D/E).
    root.getPet(kFoe).numericalProperties[NumericalPropertyIndex::SPEED] = 200;
    auto& party = root.seerRobot[kOwner].elfPets;
    party[1].is_locked = true;
    party[3].hp() = 0;
    root.forced_expel_pending[kOwner] = 1;
    const auto start = root.rng();
    auto legacy = start;
    const std::vector<ChanceOption> legal{{2, 1}, {4, 1}, {5, 1}};
    const int natural_slot = legal[legacy.next() % legal.size()].id;

    for (const auto& option : legal) {
        ForceOption force;
        force.id = option.id;
        auto branch = source.clone();
        auto& fork = branch->context();
        fork.binary_chance_replay.emplace().weighted_resolver = &force;
        skip_round(*branch);
        CHECK(force.calls == 1 && force.seen.kind == ChanceSiteKind::ForcedExpel &&
                  force.seen.state == State::BATTLE_ROUND_START && force.seen.options == legal,
              "round-start expel enumerates only the eligible real slots in order");
        CHECK_EQ(fork.on_stage[kOwner], option.id, "the forced slot actually entered the battle");
        CHECK_EQ(fork.forced_expel_pending[kOwner], 0, "forced expel was consumed in the branch");
        CHECK_EQ(fork.rng().state(), legacy.state(), "forced expel advances the ordinary stream once");
    }
    auto natural = source.clone();
    skip_round(*natural);
    CHECK_EQ(natural->context().on_stage[kOwner], natural_slot, "unforced expel keeps the legacy modulo slot");
    CHECK_EQ(natural->context().rng().state(), legacy.state(), "unforced expel consumes one draw");
    auto binary_only = source.clone();
    binary_only->context().binary_chance_replay.emplace(); // Empty binary prefix must not intercept slot IDs.
    skip_round(*binary_only);
    CHECK_EQ(binary_only->context().on_stage[kOwner], natural_slot, "binary-only probes sample native expels");
    CHECK_EQ(binary_only->context().rng().state(), legacy.state(), "binary-only expel leaves RNG aligned");

    for (bool has_substitute : {true, false}) {
        ForceOption force;
        auto branch = source.clone();
        auto& fork = branch->context();
        auto& bench = fork.seerRobot[kOwner].elfPets;
        bench[2].hp() = bench[5].hp() = 0;
        bench[4].is_locked = !has_substitute;
        fork.binary_chance_replay.emplace().weighted_resolver = &force;
        skip_round(*branch);
        CHECK_EQ(force.calls, 0, "zero or one eligible slot offers no decision");
        CHECK_EQ(fork.on_stage[kOwner], has_substitute ? 4 : 0, "singleton switches; empty bench stays put");
        CHECK_EQ(fork.rng().state(), has_substitute ? legacy.state() : start.state(),
                 "singleton expel keeps its old draw; an empty bench takes none");
        CHECK_EQ(fork.forced_expel_pending[kOwner], 0, "guard failure also clears pending expulsion");
    }
    check_decision(root);
    CHECK(root.on_stage[kOwner] == 0 && root.forced_expel_pending[kOwner] == 1 &&
              root.rng().state() == start.state() && !root.binary_chance_replay &&
              party[2].hp() > 0 && !party[4].is_locked && party[5].hp() > 0,
          "branch expulsion, replay, bench edits and draws leave the root untouched");
}

void test_clone_at_state_entry() {
    SourceBattle source;
    auto branch = source.clone();
    auto& ctx = branch->context();
    ctx.enable_tape(true);
    const auto submit0 = branch->step(kOwner, BattleCloneAction::Skip);
    const auto submit1 = branch->step(kFoe, BattleCloneAction::Skip);
    CHECK(submit0.ok && submit1.ok, submit0.error << submit1.error);
    for (int i = 0; i < 8 && ctx.currentState != State::BATTLE_FIRST_MOVE_RIGHT; ++i) {
        const auto step = branch->step();
        CHECK(step.ok, step.error);
    }
    CHECK(ctx.currentState == State::BATTLE_FIRST_MOVE_RIGHT && !ctx.need_input() &&
              ctx.is_empty && ctx.event_center_.quiescent(),
          "real stepping reaches the unexecuted move-right handler without an input wait");

    std::string error;
    auto forged = source.clone();
    forged->context().currentState = State::BATTLE_FIRST_MOVE_RIGHT;
    CHECK(!forged->clone(error) && error.find("supported handler entry") != std::string::npos,
          "setting currentState is not proof of a resumable checkpoint");
    ctx.binary_chance_replay.emplace();
    CHECK(!branch->clone(error) && error.find("active binary chance replay") != std::string::npos,
          "a real entry does not bypass the replay guard");
    ctx.binary_chance_replay.reset();

    const auto snapshot = ctx.getFullStateJson();
    const auto rng = ctx.rng();
    const auto samples = ctx.tape_.samples();
    auto copy = branch->clone(error);
    CHECK(copy != nullptr && error.empty(), error);
    CHECK(ctx.getFullStateJson() == snapshot && ctx.tape_.samples() == samples &&
              ctx.rng().state() == rng.state(), "cloning does not execute the source handler");
    CHECK(copy->context().getFullStateJson() == snapshot && copy->context().tape_.samples() == samples &&
              copy->context().rng().state() == rng.state(), "the copy starts at exactly the same entry");

    const auto fork_step = copy->step();
    CHECK(fork_step.ok, fork_step.error);
    CHECK(ctx.currentState == State::BATTLE_FIRST_MOVE_RIGHT && ctx.rng().state() == rng.state(),
          "executing the copied handler does not advance the source");
    const auto original_step = branch->step();
    CHECK(original_step.ok, original_step.error);
    CHECK(ctx.currentState == State::BATTLE_FIRST_ACTION_START &&
              ctx.preemptive_right != PreemptiveRight::NONE &&
              ctx.rng().draw_count() == rng.draw_count() + 1 &&
              ctx.tape_.samples().size() == samples.size() + 1 &&
              ctx.tape_.samples().back().state == static_cast<int>(State::BATTLE_FIRST_MOVE_RIGHT),
          "each step dispatches precisely the speed tie handler, once");
    CHECK(compare_battle_mirror_step(ctx, copy->context(), original_step, fork_step).empty(),
          "both handlers choose the same first mover and produce identical RNG, state and tape");
    CHECK(!branch->clone(error), "stepping past the entry does not certify a different handler");

    const auto original_run = branch->run();
    const auto fork_run = copy->run();
    CHECK(original_run.ok && fork_run.ok, original_run.error << fork_run.error);
    check_decision(ctx);
    check_decision(copy->context());
    CHECK(compare_battle_mirror_step(ctx, copy->context(), original_run, fork_run).empty(),
          "both branches continue to the next input decision");
}

void test_checkpoint_after_a_random_prefix() {
    SourceBattle source;
    auto& root = source.context();
    root.forced_expel_pending[kOwner] = 1;
    root.enable_tape(true);
    auto flat = source.clone();
    auto prefix = source.clone();
    const auto begin = root.rng().draw_count();

    struct ExpelAndTie final : ChanceResolver {
        int expels = 0, ties = 0;
        int choose(const ChancePoint& p) override {
            if (p.kind == ChanceSiteKind::ForcedExpel) {
                ++expels;
                return 2;
            }
            CHECK(p.kind == ChanceSiteKind::Engine && p.rule_id == static_cast<int>(EngineChanceRule::SpeedTie),
                  "the only other draw is the equal-speed tie");
            ++ties;
            return kFoe;
        }
    } whole_round, before_entry, after_entry;
    flat->context().binary_chance_replay.emplace().weighted_resolver = &whole_round;
    skip_round(*flat);
    CHECK(whole_round.expels == 1 && whole_round.ties == 1, "flat replay visits both sites");

    auto& paused = prefix->context();
    paused.binary_chance_replay.emplace().weighted_resolver = &before_entry;
    for (int side : {kOwner, kFoe}) {
        const auto result = prefix->step(side, BattleCloneAction::Skip);
        CHECK(result.ok, result.error);
    }
    for (int i = 0; i < 8 && paused.currentState != State::BATTLE_FIRST_MOVE_RIGHT; ++i) {
        const auto result = prefix->step();
        CHECK(result.ok, result.error);
    }
    CHECK(paused.currentState == State::BATTLE_FIRST_MOVE_RIGHT && paused.on_stage[kOwner] == 2 &&
              before_entry.expels == 1 && before_entry.ties == 0 &&
              paused.binary_chance_replay->classified_draws == 1,
          "the checkpoint includes an already-settled random expel");
    std::string error;
    CHECK(!prefix->clone(error), "an attached resolver is not cloneable at an audited entry");
    paused.binary_chance_replay.reset();
    auto resumed = prefix->clone(error);
    CHECK(resumed, error);
    resumed->context().binary_chance_replay.emplace().weighted_resolver = &after_entry;
    const auto suffix = resumed->run();
    CHECK(suffix.ok, suffix.error);
    CHECK(after_entry.expels == 0 && after_entry.ties == 1 &&
              resumed->context().binary_chance_replay->classified_draws == 1,
          "suffix replay never redoes expel or resubmits inputs");
    CHECK(resumed->context().rng().draw_count() == begin + 2 &&
              compare_battle_mirror_step(flat->context(), resumed->context(), {true, {}}, suffix).empty(),
          "segmented and flat replay reach the same state, RNG and tape");
    CHECK(root.on_stage[kOwner] == 0 && root.forced_expel_pending[kOwner] == 1 &&
              root.rng().draw_count() == begin, "neither replay modified the decision root");
}

void test_dispatch_on_both_sides_of_checkpoint() {
    using namespace battle_chance_detail;
    SourceBattle source;
    auto& ctx = source.context();
    // Only slots 2 and 4 can enter. All eligible pets tie on speed afterwards.
    for (int slot : {1, 3, 5}) ctx.seerRobot[kOwner].elfPets[slot].hp() = 0;
    ctx.forced_expel_pending[kOwner] = 1;
    ctx.enable_tape(true);
    auto root = source.clone();
    const auto first = root->submit(kOwner, BattleCloneAction::Skip);
    CHECK(first.ok, first.error);
    const auto& waiting = std::as_const(*root).context();
    CHECK(waiting.need_input() && waiting.operation_collected[kOwner] && !waiting.operation_collected[kFoe],
          "the source is the actual second-seat input boundary");
    const auto snapshot = waiting.getFullStateJson();
    const auto root_samples = waiting.tape_.samples();
    auto expected_rng = waiting.rng();
    expected_rng.next(); // Forced expel; both slots are legal.
    expected_rng.next(); // Speed tie.

    const auto split_sites = [](const ChancePoint& p) {
        return p.kind == ChanceSiteKind::ForcedExpel ||
               (p.kind == ChanceSiteKind::Engine && p.rule_id == static_cast<int>(EngineChanceRule::SpeedTie));
    };
    const auto run = [&](const BattleChanceOptions& options, bool checkpoints, const auto& visit) {
        return dispatch<BattleCloneBranch>(options, EngineFailure::Diverged,
            [&](const BattleCloneBranch* entry, ResolverOwner& tape, const SaveBattle& save) {
                if (entry) return replay_input(*entry, std::nullopt, tape, save);
                const SaveBattle ignore = [](std::unique_ptr<BattleCloneBranch>, BattleChanceCoverage) {};
                return replay_input(*root, BattleInput{kFoe, BattleCloneAction::Skip}, tape, checkpoints ? save : ignore);
            }, visit);
    };
    const auto reject_suffix = [&](const ChancePoint& p) {
        if (p.kind == ChanceSiteKind::Engine && split_sites(p))
            throw BinaryChanceMismatch("test divergence after the move-right checkpoint");
        return split_sites(p);
    };
    const auto failed = run({4, reject_suffix}, true, [](EngineLeaf<BattleCloneBranch>) {
        CHECK(false, "a failed suffix must not publish a half-executed leaf");
    });
    CHECK(failed.stop == BattleChanceStop::Failed && failed.failure == EngineFailure::Diverged &&
              failed.advances == 1 && failed.leaves == 0 && failed.completed_mass == 0 &&
              failed.failed_mass == 0.5L && failed.pending_mass == 0.5L,
          "suffix failure charges only the selected expel route, not its queued sibling");
    const auto cut = run({1, split_sites}, true, [](EngineLeaf<BattleCloneBranch> leaf) {
        CHECK(leaf.mass == 0.25L, "both sides of the checkpoint contribute to leaf weight");
    });
    CHECK(cut.stop == BattleChanceStop::BudgetExhausted && cut.leaves == 1 &&
              cut.completed_mass == 0.25L && cut.pending_mass == 0.75L && cut.failed_mass == 0,
          "one dispatch defers both the early and late siblings");

    std::vector<EngineLeaf<BattleCloneBranch>> flat;
    const auto baseline = run({4, split_sites}, false, [&](auto leaf) { flat.push_back(std::move(leaf)); });
    CHECK(baseline.stop == BattleChanceStop::Complete && flat.size() == 4 && baseline.checkpoint_replays == 0,
          "all four control leaves were replayed from the input boundary");
    const std::array<std::pair<int, int>, 4> order{{{2, 1}, {4, 1}, {2, 0}, {4, 0}}};
    std::size_t current = 0;
    const auto completed = run({4, split_sites}, true, [&](EngineLeaf<BattleCloneBranch> leaf) {
        const auto& fork = leaf.battle->context();
        check_decision(fork);
        CHECK(current < order.size() && leaf.dispatch_id == current + 1 && leaf.trace.size() == 2,
              "each dispatch delivers one ordered two-site trace");
        const auto [slot, first_mover] = order[current];
        CHECK(leaf.mass == 0.25L && leaf.trace[0].enumerated && leaf.trace[1].enumerated &&
                  leaf.trace[0].point.kind == ChanceSiteKind::ForcedExpel && leaf.trace[0].outcome == slot &&
                  leaf.trace[1].point.kind == ChanceSiteKind::Engine && leaf.trace[1].outcome == first_mover &&
                  fork.on_stage[kOwner] == slot && !fork.binary_chance_replay,
              "FIFO visits each expel/tie combination once, and detaches the replay before publishing");
        CHECK(leaf.coverage.engine_draws == 2 && leaf.coverage.classified_draws == 2 &&
                  leaf.coverage.sampled_draws == 0 && fork.rng().state() == expected_rng.state() &&
                  fork.rng().draw_count() == expected_rng.draw_count(), "coverage and RNG include both segments exactly once");
        const BattleCloneResult accepted{true, {}};
        const auto& reference = flat[current++];
        CHECK(leaf.trace == reference.trace &&
                  compare_battle_mirror_step(fork, reference.battle->context(), accepted, accepted).empty(),
              "segmented replay agrees with a flat replay on trace, state and tape");
    });
    CHECK(completed.stop == BattleChanceStop::Complete && current == 4 && completed.advances == 4 &&
              completed.checkpoint_replays == 2 && completed.completed_mass == 1 && completed.pending_mass == 0,
          "only the late siblings start from the move-right snapshot");
    CHECK(waiting.getFullStateJson() == snapshot && waiting.tape_.samples() == root_samples &&
              waiting.rng().state() == ctx.rng().state() && waiting.forced_expel_pending[kOwner] == 1,
          "cut, failure and retries leave the input root intact");
}

void test_pink_counters(EffectFn effect) {
    std::unique_ptr<BattleCloneBranch> survivor;
    {
        SourceBattle source;
        auto& ctx = source.context();
        cast(effect, ctx, /*count=*/3, /*pct=*/50);
        cast(effect, ctx, /*count=*/2, /*pct=*/20);
        check_pink(ctx, 80, "1121: both registrations apply; one charge spent from each");

        auto spent_first = source.clone();
        survivor = source.clone();
        auto& fork = spent_first->context();
        check_pink(fork, 80, "1121: both copied counters still reduce percent damage",
                   PinkDamageTier::PERCENT);
        check_pink(fork, 100, "1121: only the 50% counter has a charge left");
        check_pink(fork, kIncoming, "1121: copied counts were not reset to cast values");
        check_pink(ctx, 80, "1121: exhausting the first fork did not spend source charges");
    }
    skip_round(*survivor);
    auto& fork = survivor->context();
    check_pink(fork, 80, "1121: surviving fork kept both counters after source destruction");
    check_pink(fork, 100, "1121: the two surviving registration budgets are independent");
    check_pink(fork, kIncoming, "1121: surviving fork exhausts its own copied budget");
}

void test_flat_window(EffectFn effect) {
    std::unique_ptr<BattleCloneBranch> refreshed;
    std::unique_ptr<BattleCloneBranch> unchanged;
    {
        SourceBattle source;
        auto& ctx = source.context();
        cast(effect, ctx, /*rounds=*/3, /*reduction=*/30); // [r, r+3)
        CHECK_EQ(probe_red(ctx), 170, "408: initial window starts immediately");
        refreshed = source.clone();
        unchanged = source.clone();
        skip_round(*refreshed); // r+1: still in the original window
        auto& fork = refreshed->context();
        CHECK_EQ(probe_red(fork), 170, "408: the clone starts with the original window");

        // Supply the move-order input for a second-mover recast. At r+1 the
        // new window is [r+2, r+4), with a different start and duration.
        const auto saved_order = fork.ws.preemptive_right;
        fork.ws.preemptive_right = PreemptiveRight::SEER_ROBOT_2;
        cast(effect, fork, /*rounds=*/2, /*reduction=*/70);
        fork.ws.preemptive_right = saved_order;
        CHECK_EQ(probe_red(fork), kIncoming, "408: new start replaces the old window's start");
        CHECK_EQ(probe_red(ctx), 170, "408: refreshing a fork did not change the source window");
    }

    skip_round(*refreshed); // r+2: both ranges would apply here if the recast stacked
    skip_round(*unchanged);
    skip_round(*unchanged); // r+2: still in the original range
    CHECK_EQ(probe_red(refreshed->context()), 170,
             "408: recast kept the first reduction value and does not stack");
    CHECK_EQ(probe_red(unchanged->context()), 170,
             "408: control fork retained its original reduction after source destruction");
    skip_round(*refreshed);
    skip_round(*unchanged); // r+3: original range expires, refreshed range stays active
    CHECK_EQ(probe_red(unchanged->context()), kIncoming, "408: control fork expires on its own boundary");
    CHECK_EQ(probe_red(refreshed->context()), 170, "408: recast extended only the refreshed fork");
    skip_round(*refreshed); // r+4
    CHECK_EQ(probe_red(refreshed->context()), kIncoming, "408: refreshed range expires at its new end");
}

void cast_prison_guard(EffectFn effect, BattleContext& ctx, int rounds,
                       int reduction, int threshold, int anomaly_count) {
    const EffectArgs args({kOwner, kFoe, rounds, reduction, threshold, anomaly_count});
    CHECK(effect(&ctx, args) == EffectResult::kOk, "1300: moves plugin effect failed");
}

struct GuardTrace {
    std::uint64_t rng_state;
    std::array<int, kOfficialAbnormalStatusSlotCount> anomalies{};
    bool operator==(const GuardTrace&) const = default;
};

GuardTrace check_guard(BattleContext& ctx, int expected_damage, bool expect_proc,
                       const char* message, int raw_damage = 300) {
    const int damage = probe_red(ctx, DamagePhase::REDUCE_PCT, raw_damage);
    CHECK_EQ(damage, expected_damage, message);
    CHECK(!ctx.has_any_active_abnormal_status(kFoe), "1300: probe starts with a clean foe");

    // Model just the hit: run the real red pipeline and deliver the resulting
    // damage event without a DB-assembled skill or spending either pet's HP.
    int& raw = ctx.ws.raw_attack_damage[kFoe];
    const int saved_raw = raw;
    raw = raw_damage;
    BattleEvent event{EventType::EVENT_TAKE_DAMAGE, kFoe, kOwner, damage,
                      static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE)};
    event.damage_kind = static_cast<int>(DamageKind::NORMAL);
    auto expected_rng = ctx.rng();
    if (expect_proc) {
        // Two distinct picks at 100% and no resistance rolls on the fixture.
        expected_rng.next();
        expected_rng.next();
    }
    deliver_event(ctx, event);
    raw = saved_raw;
    CHECK_EQ(ctx.rng().state(), expected_rng.state(), message);
    CHECK(ctx.has_any_active_abnormal_status(kFoe) == expect_proc, message);

    GuardTrace trace{ctx.rng().state()};
    for (int id = 0; id < kOfficialAbnormalStatusSlotCount; ++id) {
        trace.anomalies[id] = ctx.get_abnormal_status_end_round(kFoe, id);
    }
    ctx.clear_on_stage_abnormal_statuses(kFoe);
    return trace;
}

void test_prison_guard_window(EffectFn effect) {
    std::unique_ptr<BattleCloneBranch> refreshed;
    std::unique_ptr<BattleCloneBranch> unchanged;
    std::unique_ptr<BattleCloneBranch> switched;
    {
        SourceBattle source;
        auto& ctx = source.context();
        cast_prison_guard(effect, ctx, 3, 50, 280, 2); // [r, r+3)
        check_guard(ctx, 140, false, "1300: damage equal to the raw threshold does not proc", 280);

        refreshed = source.clone();
        unchanged = source.clone();
        const auto initial = check_guard(ctx, 150, true,
                                        "1300: watcher uses raw 300, not reduced damage 150");
        auto& fork = refreshed->context();
        CHECK(check_guard(fork, 150, true, "1300: first fork starts in the original window") == initial,
              "1300: first fork reproduces source RNG and anomalies");
        CHECK(check_guard(unchanged->context(), 150, true, "1300: control fork starts in the original window") == initial,
              "1300: control fork reproduces source RNG and anomalies independently");
        switched = source.clone(); // same RNG position as the other forks

        skip_round(*refreshed); // r+1; a second-mover recast replaces the window with [r+2, r+4)
        const auto saved_order = fork.ws.preemptive_right;
        fork.ws.preemptive_right = PreemptiveRight::SEER_ROBOT_2;
        cast_prison_guard(effect, fork, 2, 70, 999, 1);
        fork.ws.preemptive_right = saved_order;
        CHECK_EQ(fork.event_center_.watch_count(EventType::EVENT_TAKE_DAMAGE), 1,
                 "1300: recast did not add a second watcher");
        check_guard(fork, 300, false, "1300: the later start disables both halves at r+1");
        check_guard(ctx, 150, true, "1300: recasting the fork did not replace the source window");
    }

    skip_round(*unchanged); // r+1
    const auto control = check_guard(unchanged->context(), 150, true,
                                     "1300: unchanged fork still has both halves after source destruction");
    skip_round(*switched);
    auto& after_switch = switched->context();
    const int next_slot = (after_switch.on_stage[kOwner] + 1) % 6;
    const auto result = switched->submit(kOwner, BattleCloneAction::ChoosePet, next_slot);
    CHECK(result.ok, result.error);
    CHECK_EQ(after_switch.on_stage[kOwner], next_slot, "1300: owner actually switched pets");
    CHECK(check_guard(after_switch, 300, true, "1300: switch drops red reduction but keeps the TEAM watcher") == control,
          "1300: the surviving TEAM watcher produces the same RNG and anomalies after switching");

    skip_round(*refreshed); // r+2: both the old and the refreshed window would be active if stacked
    skip_round(*unchanged);
    check_guard(refreshed->context(), 150, true,
                "1300: both refreshed halves activate with the original parameters, without stacking");
    check_guard(unchanged->context(), 150, true, "1300: control fork is still inside its original window");
    skip_round(*refreshed);
    skip_round(*unchanged); // r+3
    check_guard(unchanged->context(), 300, false, "1300: both control halves expire at the original end");
    check_guard(refreshed->context(), 150, true, "1300: both refreshed halves survive the original end");
    skip_round(*refreshed); // r+4
    check_guard(refreshed->context(), 300, false, "1300: both refreshed halves expire together");
}

constexpr int kWatcherTraceSlot = 42;
const BattleEvent kWatcherEvent{EventType::EVENT_HIT, kOwner, kFoe, 17};

int& watcher_trace(BattleContext& ctx) {
    return storage_cast<int&>(ctx.plugin_storage.at(kWatcherTraceSlot));
}

int register_trace_watcher(BattleContext& ctx, int digit, bool once = false) {
    return ctx.event_center_.register_watcher(
        kWatcherEvent.type, kOwner, ctx.roundCount, /*duration_rounds=*/0, once,
        [digit](BattleContext* battle, const BattleEvent&) {
            int& trace = watcher_trace(*battle);
            trace = trace * 10 + digit;
        },
        WatcherScope::ON_STAGE, ctx.watcher_valid_id[kOwner], /*source_effect_id=*/0,
        BattleCallbackCopy::Audited);
}

void test_audited_watchers() {
    SourceBattle source;
    auto& ctx = source.context();
    ctx.plugin_storage.emplace(kWatcherTraceSlot, 0);
    const int first = register_trace_watcher(ctx, 1);
    const int once = register_trace_watcher(ctx, 2, true);
    const int last = register_trace_watcher(ctx, 3);
    const int retired = register_trace_watcher(ctx, 9);
    ctx.event_center_.remove_watcher(retired); // leave a hole above every live ID

    auto branch = source.clone();
    auto& fork = branch->context();
    const auto& copied = fork.event_center_.watchers();
    CHECK(copied.size() == 3 && copied.contains(first) && copied.contains(once) && copied.contains(last),
          "clone preserves all live watcher IDs and does not restore a removed watcher");
    const int added = register_trace_watcher(fork, 4);
    CHECK_EQ(added, retired + 1, "clone preserves the next ID, including the removed slot");
    CHECK_EQ(ctx.event_center_.watch_count(kWatcherEvent.type), 3, "fork registration is local");

    deliver_event(fork, kWatcherEvent);
    CHECK_EQ(watcher_trace(fork), 1234, "clone delivers copied watchers in the original order, new one last");
    CHECK_EQ(watcher_trace(ctx), 0, "copied watchers write to their delivery context, not the source");
    CHECK(!copied.contains(once) && ctx.event_center_.watchers().contains(once),
          "once consumption removes only the fork's watcher ID");
    fork.event_center_.remove_watcher(first);
    watcher_trace(fork) = 0;
    deliver_event(fork, kWatcherEvent);
    CHECK_EQ(watcher_trace(fork), 34, "once and explicitly removed fork watchers do not run again");

    deliver_event(ctx, kWatcherEvent);
    CHECK_EQ(watcher_trace(ctx), 123, "source retains both watchers removed from the fork");
    watcher_trace(ctx) = 0;
    deliver_event(ctx, kWatcherEvent);
    CHECK_EQ(watcher_trace(ctx), 13, "source consumes its once watcher on its own first delivery");
}

void test_watcher_clone_rejections() {
    SourceBattle source;
    auto& ctx = source.context();
    auto& events = ctx.event_center_;
    const int unaudited = events.register_watcher(
        kWatcherEvent.type, kOwner, ctx.roundCount, 0, false,
        [](BattleContext*, const BattleEvent&) {});
    std::string error;
    CHECK(!source.try_clone(error) && error.find("unverified watcher") != std::string::npos,
          "watcher clone admission is opt-in even for a captureless callback");
    events.remove_watcher(unaudited);

    ctx.plugin_storage.emplace(kWatcherTraceSlot, 0);
    register_trace_watcher(ctx, 1);
    events.emit(kWatcherEvent);
    CHECK(!source.try_clone(error) && error.find("pending") != std::string::npos,
          "a pending event blocks cloning even with only audited watchers");
    CHECK_EQ(watcher_trace(ctx), 0, "clone rejection does not deliver the queued event");
    events.drain(&ctx, ctx.roundCount, ctx.watcher_valid_id);
    CHECK_EQ(watcher_trace(ctx), 1, "the original queued event is still delivered exactly once");
    CHECK(source.try_clone(error) != nullptr, error);
}

void test_parallel_branches(EffectFn effect) {
    std::array<std::unique_ptr<BattleCloneBranch>, 3> branches;
    {
        SourceBattle source;
        cast(effect, source.context(), /*count=*/3, /*pct=*/50);
        for (auto& branch : branches) branch = source.clone();
    }
    struct Trace {
        std::array<int, 5> damage{};
        std::array<int, 5> rolls{};
        int rounds = 0;
        bool operator==(const Trace&) const = default;
    };
    const auto advance = [](BattleCloneBranch& branch) {
        Trace trace;
        for (std::size_t i = 0; i < trace.damage.size(); ++i) {
            if (!branch.submit(kOwner, BattleCloneAction::Skip) ||
                !branch.submit(kFoe, BattleCloneAction::Skip)) break;
            trace.damage[i] = probe_pink(branch.context());
            trace.rolls[i] = sample_fixture_ticket(branch.context());
            ++trace.rounds;
        }
        return trace;
    };
    const Trace serial = advance(*branches[0]);
    Trace parallel[2];
    std::thread a([&] { parallel[0] = advance(*branches[1]); });
    std::thread b([&] { parallel[1] = advance(*branches[2]); });
    a.join();
    b.join();
    CHECK_EQ(serial.rounds, 5, "serial branch completed each round");
    CHECK((serial.damage == std::array{100, 100, 100, 200, 200}), "charges work across rounds");
    CHECK(parallel[0] == serial && parallel[1] == serial,
          "independently scheduled branches reproduce the serial RNG and effect trace");
}

// P3-A / ABI v15: kernel-reserved int flags and FaithTarget(517) are value payloads.
// This case runs in the untraced acceptance suite, like the existing chance probes;
// its additional fixture transitions do not rewrite established D16 golden streams.
void test_p3a_storage_flags_and_faith() {
    SourceBattle source;
    auto& ctx = source.context();
    const auto& api = core_api();
    CHECK(!api.is_spirit_king(nullptr, 0, 0) && !api.has_hp_consume_kit(nullptr, 0, 0),
          "flag queries reject null contexts");
    CHECK(!api.is_spirit_king(&ctx, -1, 0) && !api.is_spirit_king(&ctx, 0, 6) &&
              !api.has_hp_consume_kit(&ctx, 2, 0) && !api.has_hp_consume_kit(&ctx, 0, -1),
          "flag queries reject invalid sides and slots");
    for (int side = 0; side < 2; ++side) {
        for (int slot = 0; slot < 6; ++slot) {
            auto& pet = ctx.seerRobot[side].elfPets[slot];
            const auto size = pet.soulmark_storage.size();
            CHECK(!api.is_spirit_king(&ctx, side, slot) && !api.has_hp_consume_kit(&ctx, side, slot),
                  "missing assembly flags are false, including off-stage slots");
            CHECK_EQ(pet.soulmark_storage.size(), size, "read-only queries do not insert keys");
            if ((side + slot) % 2 == 0) pet.soulmark_storage[pet_storage::kSpiritKingFlag] = 1;
            if (slot % 3 == 0) pet.soulmark_storage[pet_storage::kHpConsumeKit] = 1;
            pet.soulmark_storage[kFaithTargetStorageKey] = FaithTarget{1 - side, (slot + 1) % 6};
            pet.on_stage_storage[kFaithTargetStorageKey] = FaithTarget{side, slot};
        }
    }
    // Keep all pre-existing whitelist payload kinds admitted alongside the sixth type.
    ctx.plugin_storage[6000] = StorageValue{};
    ctx.plugin_storage[6001] = 7;
    ctx.plugin_storage[6002] = true;
    ctx.plugin_storage[6003] = std::string("value");
    ctx.plugin_storage[6004] = std::pair<int, int>{2, 3};
    ctx.plugin_storage[6005] = std::array<int, 12>{};
    const auto state = ctx.rng().state();
    auto branch = source.clone();
    auto& fork = branch->context();
    for (int side = 0; side < 2; ++side) {
        for (int slot = 0; slot < 6; ++slot) {
            CHECK_EQ(api.is_spirit_king(&fork, side, slot), (side + slot) % 2 == 0,
                     "copied spirit-king flag matches every roster slot");
            CHECK_EQ(api.has_hp_consume_kit(&fork, side, slot), slot % 3 == 0,
                     "copied HP-consume-kit flag matches every roster slot");
            auto& copied = fork.seerRobot[side].elfPets[slot];
            auto& faith = storage_cast<FaithTarget&>(copied.soulmark_storage.at(kFaithTargetStorageKey));
            CHECK(faith.side == 1 - side && faith.slot == (slot + 1) % 6,
                  "FaithTarget retains its exact side/slot value");
            const auto staged = storage_cast<FaithTarget>(copied.on_stage_storage.at(kFaithTargetStorageKey));
            CHECK(staged.side == side && staged.slot == slot, "stage storage uses the same admission whitelist");
            faith.slot = -1;
            CHECK_EQ(storage_cast<FaithTarget>(ctx.seerRobot[side].elfPets[slot].soulmark_storage.at(kFaithTargetStorageKey)).slot,
                     (slot + 1) % 6, "FaithTarget copies do not alias the source");
        }
    }
    fork.getPet(0).soulmark_storage[pet_storage::kSpiritKingFlag] = 0;
    CHECK(!api.is_spirit_king(&fork, 0, 0) && api.is_spirit_king(&ctx, 0, 0),
          "copied flag writes do not mutate the source");
    auto aliased = std::make_shared<int>(11);
    for (auto* storage : {&ctx.getPet(0).soulmark_storage, &ctx.getPet(0).on_stage_storage}) {
        (*storage)[42] = aliased;
        std::string error;
        CHECK(!source.try_clone(error) && error.find("[42]: unverified payload") != std::string::npos,
              "unknown pointer payloads still fail closed after FaithTarget admission");
        storage->erase(42);
    }
    CHECK_EQ(ctx.rng().state(), state, "flag queries, clone and rejections never consume source RNG");
}

void test_partial_decision_and_rejections() {
    SourceBattle source;
    auto& ctx = source.context();
    ctx.enable_tape(true);
    ctx.set_defeat_effects_suppressed(kOwner, true);
    ctx.getPet(kOwner).on_stage_storage[42] = 7;
    source.skip(kOwner);
    CHECK(ctx.operation_collected[kOwner] && !ctx.operation_collected[kFoe], "source has one pending choice");
    std::string error;
    auto branch = source.try_clone(error);
    CHECK(branch != nullptr, error);
    auto& fork = branch->context();
    CHECK(fork.operation_collected[kOwner] && !fork.operation_collected[kFoe], "clone keeps pending choice");
    CHECK_EQ(storage_cast<int>(fork.getPet(kOwner).on_stage_storage.at(42)), 7, "copy value payload");
    fork.getPet(kOwner).on_stage_storage[42] = 8;
    CHECK_EQ(storage_cast<int>(ctx.getPet(kOwner).on_stage_storage.at(42)), 7, "copied payload is local");
    CHECK(!branch->submit(kOwner, BattleCloneAction::Skip), "already collected side cannot submit again");
    CHECK(fork.event_center_.defeat_effects_suppressed[0] == ctx.event_center_.defeat_effects_suppressed[0],
          "event suppression is copied");
    const int initial_seq = ctx.tape_.next_seq();
    CHECK_EQ(fork.tape_.next_seq(), initial_seq, "copy tape sequence");

    const BattleEvent event{EventType::EVENT_HIT, kOwner, kFoe, 17};
    fork.event_center_.emit(event);
    CHECK(branch->submit(kFoe, BattleCloneAction::Skip), "clone completes pending round");
    CHECK_EQ(ctx.tape_.next_seq(), initial_seq, "fork did not advance source tape");
    ctx.event_center_.emit(event);
    source.skip(kFoe);
    CHECK_EQ(fork.roundCount, ctx.roundCount, "source and fork get to the same round");
    CHECK_EQ(fork.rng().state(), ctx.rng().state(), "same commands consume the same RNG stream");
    const auto& source_samples = ctx.tape_.samples();
    const auto& fork_samples = fork.tape_.samples();
    CHECK_EQ(fork_samples.size(), source_samples.size(), "source and fork capture the same number of samples");
    bool recorded = false;
    for (std::size_t i = 0; i < source_samples.size(); ++i) {
        const auto& a = source_samples[i];
        const auto& b = fork_samples[i];
        CHECK(a.seq == b.seq && a.state == b.state && a.round == b.round, "sample order is preserved");
        CHECK_EQ(a.events.size(), b.events.size(), "event sink was rebound to the fork");
        for (std::size_t j = 0; j < a.events.size(); ++j) {
            const auto& x = a.events[j];
            const auto& y = b.events[j];
            CHECK(x.type == y.type && x.actor == y.actor && x.target == y.target && x.amount == y.amount,
                  "source and fork record identical event payloads");
            recorded = recorded || (x.type == event.type && x.amount == event.amount);
        }
    }
    CHECK(recorded, "event tape test must observe the inserted event");

    const auto state = ctx.rng().state();
    auto aliased = std::make_shared<int>(3);
    ctx.plugin_storage[42] = aliased;
    CHECK(!source.try_clone(error) && error.find("plugin_storage[42]") != std::string::npos,
          "unknown any rejects with its slot");
    CHECK_EQ(*aliased, 3, "clone rejection does not mutate existing state");
    ctx.plugin_storage.erase(42);
    ctx.getPet(kOwner).soulMark.args.extra = aliased.get();
    CHECK(!source.try_clone(error) && error.find("arguments") != std::string::npos,
          "external extra pointer must not be copied");
    ctx.getPet(kOwner).soulMark.args.extra = nullptr;
    ctx.register_pink_damage_effect(PinkDamagePhase::REDUCE_EXTRA, kOwner,
                                    [](BattleContext*, int) {});
    CHECK(!source.try_clone(error) && error.find("unverified pink-damage") != std::string::npos,
          "empty capture is not an implicit admission");
    CHECK_EQ(ctx.rng().state(), state, "clone rejection never consumes source RNG");
}
} // namespace

int main(int argc, char** argv) {
    // Use the build's plugin, not the potentially stale copy in resources/.
    // A directory argument is available for custom build layouts.
    const auto plugin_dir = argc > 1 ? std::filesystem::path(argv[1])
        : std::filesystem::absolute(argv[0]).parent_path() / "plugins" / "moves_lib";
    auto& moves = EffectFactory::getInstance(plugin_dir.string());
    const EffectFn pink_reduce = moves.getEffect(kPinkReduce).logic;
    const EffectFn flat_reduce = moves.getEffect(kFlatReduce).logic;
    const EffectFn prison_guard = moves.getEffect(kPrisonGuard).logic;
    CHECK(pink_reduce && flat_reduce && prison_guard,
          "moves plugin must register 1121, 408 and 1300: " << plugin_dir);
    if (scenario::run_chance_probes()) {
        test_weighted_draws();
        test_callback_chance_replay();
        test_forced_expel_choices();
        test_clone_at_state_entry();
        test_checkpoint_after_a_random_prefix();
        test_dispatch_on_both_sides_of_checkpoint();
    }
    test_pink_counters(pink_reduce);
    test_flat_window(flat_reduce);
    test_prison_guard_window(prison_guard);
    test_audited_watchers();
    test_watcher_clone_rejections();
    // The parallel workers validate their own ordered results; their shared D16 stream interleaves.
    if (scenario::run_chance_probes()) {
        test_parallel_branches(pink_reduce);
        test_p3a_storage_flags_and_faith();
    }
    test_partial_decision_and_rejections();
}
