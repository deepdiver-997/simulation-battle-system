#include <entities/elf-pet.h>
#include <fsm/battleContext.h>
#include <fsm/battleFsm.h>
#include <fsm/battle_clone.h>
#include <fsm/iControlBlock.h>
#include <primitives/battle_primitives.h>

#include <array>
#include <iostream>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

// Synthetic registrations only; this process does not load production plugins.
constexpr int kMark = 990190;
constexpr int kHost = 990191;
constexpr int kOther = 990192;
constexpr State kRoundStart = State::BATTLE_ROUND_START;
constexpr State kRefresh = State::BATTLE_ROUND_COMPLETION;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

EffectResult boost(BattleContext* ctx, const EffectArgs& args) {
    (void)stat_change(ctx, args.int_args[0], 1, args.int_args[3]);
    return EffectResult::kOk;
}

EffectResult other(BattleContext*, const EffectArgs&) { return EffectResult::kOk; }
void pre_battle(BattleContext*, int, int) {}
void enter(BattleContext*, int) {}

SOUL_PROGRAM_AUDITED(kMark, kHost, 3, SoulMarkNodeRef(kRoundStart, &boost))

SoulMark mark(int id = kMark, int host = kHost) {
    SoulMark result(id, {}, {}, EffectArgs({0, 0, 1}));
    result.monster_id = host;
    return result;
}

ElfPet pet(int id, SoulMark soul = {}) {
    const Skills blank(Skills::EmptyPetTag{});
    numerical_properties stats{};
    stats[NumericalPropertyIndex::HP] = 500;
    stats[NumericalPropertyIndex::SPEED] = 100;
    return ElfPet(id, "soul clone fixture", {0, 0}, Gender::NONE, std::move(soul), {}, stats,
                  500, 0, false, {blank, blank, blank, blank, blank});
}

class SourceBattle {
    struct Control final : IControlBlock, BattleCloneControl {
        const BattleContext* source = nullptr;
        const BattleFsm* engine = nullptr;
        std::string error;
        bool clone_source_certified(const BattleContext& ctx, const BattleFsm& fsm) const noexcept override {
            return source == &ctx && engine == &fsm;
        }
        void wait_for_input(BattleContext*) override {}
        void async_write(int, const std::string& data, BattleContext*, BattleFsm*) override { error = data; }
        void on_fsm_paused(BattleContext*) override {}
    } control_;
    BattleFsm fsm_{false};
    BattleContext ctx_;

public:
    explicit SourceBattle(const SeerRobot* robots) : ctx_(&control_, robots, false, 646u) {
        control_.source = &ctx_;
        control_.engine = &fsm_;
        fsm_.run(&ctx_);
        check(control_.error.empty() && ctx_.need_input(), "start real FSM: " + control_.error);
    }
    BattleContext& context() { return ctx_; }
    std::unique_ptr<BattleCloneBranch> clone(std::string& error) {
        std::lock_guard lock(ctx_.run_mutex);
        return BattleClone::owned_at_decision(ctx_, error);
    }
    void play() {
        for (int side = 0; side < 2; ++side) {
            const int packet[] = {side, static_cast<int>(BattleFsm::ActionType::NONE), 0, 0};
            const auto* bytes = reinterpret_cast<const char*>(packet);
            ctx_.m_buffer.assign(bytes, bytes + sizeof(packet));
            ctx_.is_empty = false;
            fsm_.run(&ctx_);
            check(control_.error.empty(), control_.error);
        }
    }
};

std::unique_ptr<SourceBattle> start(SoulMark soul = mark(), int id = kHost) {
    const auto blank = pet(kOther);
    const SeerRobot robots[] = {SeerRobot({pet(id, std::move(soul)), blank, blank, blank, blank, blank}),
                               SeerRobot({blank, blank, blank, blank, blank, blank})};
    return std::make_unique<SourceBattle>(robots);
}

void rejected(SourceBattle& source, const char* why) {
    std::string error;
    check(!source.clone(error) && error.find(why) != std::string::npos,
          std::string("expected clone rejection for ") + why + ", got: " + error);
}

void play(BattleCloneBranch& branch, bool switch_away = false) {
    using Action = BattleCloneAction;
    auto result = branch.submit(0, switch_away ? Action::ChoosePet : Action::Skip, switch_away ? 1 : 0);
    check(result.ok, result.error);
    result = branch.submit(1, Action::Skip);
    check(result.ok, result.error);
}

void test_runtime() {
    auto source = start();
    auto& ctx = source->context();
    auto& stage = ctx.soul_mark_effects.at(kRoundStart, 0);
    auto& refresh = ctx.updater_effects.at(kRefresh, 0);
    check(stage.size() == 1 && refresh.size() == 1, "initialization must materialize both nodes");
    // P2 后 Effect 核不可变（shared const core）：以**同键重注册篡改变体**模拟
    // "节点被改写→准入拒绝"，再以原值同键重注册恢复准入。
    const ContinuousEffect base_stage = stage.begin()->second;
    const ContinuousEffect base_updater = refresh.begin()->second;
    const Effect* base_stage_effect = base_stage.getEffect();
    const Effect* base_updater_effect = base_updater.getEffect();
    auto tamp = [&](TimedBucket& bucket, State state, const ContinuousEffect& base,
                    std::function<void(Effect&)> tweak) {
        Effect altered = *base.getEffect();
        if (tweak) tweak(altered);
        ContinuousEffect node(altered, state, 0, base.getDurationRounds(),
                              base.getRegisteredRound());
        node.source_id_ = base.source_id_;
        node.scope_ = base.scope_;
        bucket.register_effect(state, 0, std::move(node), ctx.round_effect_valid_id[0]);
    };
    auto tamp_stage = [&](std::function<void(Effect&)> tweak) {
        tamp(ctx.soul_mark_effects, kRoundStart, base_stage, std::move(tweak));
    };
    auto tamp_updater = [&](std::function<void(Effect&)> tweak) {
        tamp(ctx.updater_effects, kRefresh, base_updater, std::move(tweak));
    };
    tamp_stage([](Effect& e) { e.args.owned_int_args[2] = 1; });
    rejected(*source, "unverified timed effect");
    tamp_stage(nullptr);
    tamp_stage([](Effect& e) { e.args.owned_int_args[3] = 99; });
    rejected(*source, "unverified timed effect");
    tamp_stage(nullptr);
    tamp_stage([](Effect& e) { e.logic = &other; });
    rejected(*source, "unverified timed effect");
    tamp_stage(nullptr);
    check(base_stage_effect->logic == &boost, "stage core logic stays the audited entry");
    tamp_updater([](Effect& e) { e.logic = &other; });
    rejected(*source, "unverified timed effect");
    tamp_updater(nullptr);
    tamp_updater([](Effect& e) { e.args.owned_int_args[1] = kMark + 1; });
    rejected(*source, "unverified timed effect");
    tamp_updater(nullptr);

    const int initial_level = ctx.ability_levels[0][1];
    const int initial_registration = stage.begin()->second.getRegisteredRound();
    std::string error;
    auto branch = source->clone(error);
    check(branch != nullptr, "audited marker must clone: " + error);
    auto& copied = branch->context();
    check(copied.soul_mark_effects.at(kRoundStart, 0).size() == 1 &&
          copied.updater_effects.at(kRefresh, 0).size() == 1, "both runtime buckets must be copied");
    play(*branch);
    check(copied.ability_levels[0][1] == initial_level + 1, "branch executes the copied soul node");
    check(ctx.ability_levels[0][1] == initial_level, "branch does not write into its mother");
    check(copied.soul_mark_effects.at(kRoundStart, 0).begin()->second.getRegisteredRound() > initial_registration,
          "branch refresher must re-register the stage entry");
    source->play();
    check(ctx.ability_levels[0][1] == copied.ability_levels[0][1] && ctx.rng().state() == copied.rng().state(),
          "same actions give the same levels and RNG");
    source.reset();
    play(*branch, true);
    check(copied.on_stage[0] == 1 && copied.ability_levels[0][1] == 0,
          "branch survives source destruction and does not refresh a parked host's stage effect");
    check(branch->clone(error) != nullptr, "parked standard refresher must remain cloneable: " + error);
}

void test_program_identity(SoulMarkManager& registry) {
    rejected(*start(mark(kMark, kOther), kOther), "unverified soul mark");
    auto short_args = mark();
    short_args.args = EffectArgs({0, 0});
    rejected(*start(std::move(short_args)), "unverified soul mark");

    auto switched = start();
    auto& offstage = switched->context();
    auto& old_node = offstage.soul_mark_effects.at(kRoundStart, 0).begin()->second;
    offstage.on_stage[0] = 1;
    ++offstage.round_effect_valid_id[0];
    std::string error;
    check(switched->clone(error) != nullptr, "stale stage entry is safe to copy: " + error);
    old_node.valid_id_ = offstage.round_effect_valid_id[0];
    rejected(*switched, "unverified timed effect");
    for (int variant = 0; variant < 5; ++variant) {
        auto soul = mark();
        auto& node = soul.program_.front();
        switch (variant) {
        case 0: node.effect_fn = &other; break;
        case 1: node.once = true; break;
        case 2: node.duration_rounds = 2; break;
        case 3: node.scope = SoulScope::ROSTER; break;
        case 4: soul.hooks_.on_enter = &enter; break;
        }
        rejected(*start(std::move(soul)), "unverified soul mark");
    }
    auto duplicate = start();
    duplicate->context().seerRobot[0].elfPets[2] = pet(kHost, mark());
    rejected(*duplicate, "unverified soul mark");

    auto old = start();
    const std::vector nodes{SoulMarkNodeRef(kRoundStart, &boost)};
    registry.registerAuditedSoulMarkProgram(kMark, kHost, 3, nodes);
    rejected(*old, "unverified soul mark");
    auto fresh = start();
    error.clear();
    check(fresh->clone(error) != nullptr, "fresh audited generation: " + error);
    registry.registerSoulMarkProgram(kMark, nodes);
    rejected(*fresh, "unverified soul mark");
    rejected(*start(), "unverified soul mark");

    registry.registerAuditedSoulMarkProgram(kMark, kHost, 3, nodes);
    EffectFactory::getInstance().registerSoulMarkPreBattle(kMark, PreBattlePhase::STAT_MODIFY, &pre_battle);
    rejected(*start(), "unverified soul mark");
}

}  // namespace

int main() {
    try {
        auto& registry = SoulMarkManager::getInstance();
        plugin_reg::flush(&registry);
        test_runtime();
        test_program_identity(registry);
        std::cout << "soul clone admission PASS\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
