// P3-B B2 allocation regression: source -> blueprint deep-copies each nonempty
// C-array vector exactly once; materialization transfers that allocation. The
// clone-only constructor must not allocate the normal room's 1024-byte buffer.
// Basis: BATTLE_CLONE_FIELDS ownership contract and BattleClone::owned_at_decision.
// This allocation probe runs in the required untraced suite. D16 tracing adds
// unrelated allocations, so the traced golden pass leaves this fixture dormant.
#include <fsm/battle_clone.h>
#include <fsm/battleContext.h>
#include <fsm/battleFsm.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <new>
#include <string>

#include "scenario_harness.h"

namespace allocation_probe {
constexpr std::size_t sizes[] = {
    37 * sizeof(BattleContext::AttackDamageBoost),
    41 * sizeof(BattleContext::AttackDamageBoost),
    29 * sizeof(ExtraSpirit), 31 * sizeof(ExtraSpirit), 1024};
thread_local bool enabled = false;
thread_local std::array<std::size_t, 5> counts{};
thread_local std::size_t all_allocations = 0;
void record(std::size_t size) noexcept {
    if (!enabled) return;
    ++all_allocations;
    for (std::size_t i = 0; i < counts.size(); ++i) {
        if (size == sizes[i]) ++counts[i];
    }
}
}

// Test-executable-only interception: no production hooks or hot-path branches.
void* operator new(std::size_t size) {
    if (void* ptr = std::malloc(size ? size : 1)) {
        allocation_probe::record(size);
        return ptr;
    }
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete[](void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete[](void* ptr, std::size_t) noexcept { std::free(ptr); }

namespace {
ElfPet fixture_pet(int id) {
    const Skills empty(Skills::EmptyPetTag{});
    numerical_properties stats{};
    stats[NumericalPropertyIndex::HP] = 500;
    stats[NumericalPropertyIndex::SPEED] = 100;
    return ElfPet(id, "B2", {0, 0}, Gender::NONE, {}, {}, stats, 500, 0, false,
                  {empty, empty, empty, empty, empty});
}

class Source {
    struct Control final : scenario::StubControlBlock, BattleCloneControl {
        const BattleContext* ctx = nullptr;
        const BattleFsm* fsm = nullptr;
        bool clone_source_certified(const BattleContext& c, const BattleFsm& f) const noexcept override {
            return ctx == &c && fsm == &f && c.control_block_ == this;
        }
    } control_;
    BattleFsm fsm_{false};
    SeerRobot robots_[2]{SeerRobot(scenario::make_party(fixture_pet(1))),
                         SeerRobot(scenario::make_party(fixture_pet(2)))};
    BattleContext ctx_{&control_, robots_, false, 1234u};
public:
    Source() {
        CHECK_EQ(ctx_.m_buffer.size(), 1024, "normal construction retains its initial buffer");
        control_.ctx = &ctx_;
        control_.fsm = &fsm_;
        fsm_.run(&ctx_);
        CHECK(ctx_.need_input(), "fixture reached a certified decision");
        ctx_.m_buffer.clear(); // no blueprint buffer allocation can hide the ctor's allocation
        ctx_.is_empty = true;
    }
    BattleContext& ctx() { return ctx_; }
    std::unique_ptr<BattleCloneBranch> clone(std::string& error) {
        std::lock_guard<std::mutex> lock(ctx_.run_mutex);
        return BattleClone::owned_at_decision(ctx_, error);
    }
};
}

int main() {
    if (std::getenv("SBS_SCENARIO_TRACE")) return 0;
    Source source;
    auto& ctx = source.ctx();
    for (int side = 0; side < 2; ++side) {
        const int grants = side == 0 ? 37 : 41;
        const int spirits = side == 0 ? 29 : 31;
        for (int i = 0; i < grants; ++i)
            ctx.attack_boost_grants[side].push_back({1256, 3 + i, 7 + i});
        for (int i = 0; i < spirits; ++i)
            ctx.extra_spirits[side].push_back({8 + i, ExtraSpiritState::DEAD, 0, side, -1});
    }
    const auto state = ctx.rng().state();
    std::string error;
    allocation_probe::counts.fill(0);
    allocation_probe::all_allocations = 0;
    allocation_probe::enabled = true;
    auto branch = source.clone(error);
    allocation_probe::enabled = false;
    CHECK(branch != nullptr, error);
    const auto empty_storage_allocations = allocation_probe::all_allocations;
    std::fprintf(stderr, "B2 allocation counts: %zu %zu %zu %zu %zu\n", allocation_probe::counts[0],
                 allocation_probe::counts[1], allocation_probe::counts[2],
                 allocation_probe::counts[3], allocation_probe::counts[4]);
    CHECK((allocation_probe::counts == std::array<std::size_t, 5>{1, 1, 1, 1, 0}),
          "each C-array payload allocates once; clone ctor allocates no 1024-byte buffer");
    auto& fork = branch->context();
    CHECK(fork.m_buffer.empty(), "materialization preserves an empty source buffer");
    for (int side = 0; side < 2; ++side) {
        const auto& a = ctx.attack_boost_grants[side];
        auto& b = fork.attack_boost_grants[side];
        CHECK(a.size() == b.size() && a.data() != b.data(), "grant payload is copied, not borrowed");
        for (std::size_t i = 0; i < a.size(); ++i) {
            CHECK(a[i].source_effect_id == b[i].source_effect_id && a[i].remaining == b[i].remaining &&
                      a[i].pct == b[i].pct, "all grant fields survive materialization");
        }
        b[0].pct = 999;
        CHECK_EQ(a[0].pct, 7, "fork grant mutation does not touch source");
        const auto& x = ctx.extra_spirits[side];
        auto& y = fork.extra_spirits[side];
        CHECK(x.size() == y.size() && x.data() != y.data(), "extra spirits are copied, not borrowed");
        for (std::size_t i = 0; i < x.size(); ++i) {
            CHECK(x[i].element == y[i].element && x[i].state == y[i].state &&
                      x[i].source_effect_id == y[i].source_effect_id &&
                      x[i].source_side == y[i].source_side && x[i].linked_slot == y[i].linked_slot,
                  "all extra-spirit fields survive materialization");
        }
        y[0].state = ExtraSpiritState::VANISHED;
        CHECK(x[0].state == ExtraSpiritState::DEAD, "fork spirit mutation does not touch source");
    }
    CHECK_EQ(ctx.rng().state(), state, "materialization does not consume source RNG");

    // P3-B storage integration: 24 pet storages + battle storage, three POD keys
    // each. Compare total allocations against the exact same certified source
    // with empty storages; all other clone payloads and RNG stay unchanged.
    for (int side = 0; side < 2; ++side) {
        for (auto& pet : ctx.seerRobot[side].elfPets) {
            for (auto* storage : {&pet.soulmark_storage, &pet.on_stage_storage}) {
                (*storage)[11] = 1;
                (*storage)[7] = true;
                (*storage)[23] = std::pair<int, int>{4, 5};
            }
        }
    }
    ctx.plugin_storage = {{11, 1}, {7, true}, {23, std::pair<int, int>{4, 5}}};
    std::string populated_error;
    allocation_probe::all_allocations = 0;
    allocation_probe::enabled = true;
    auto populated = source.clone(populated_error);
    allocation_probe::enabled = false;
    CHECK(populated != nullptr, populated_error);
    std::fprintf(stderr, "FLAT_CLONE_ALLOC empty=%zu typed75=%zu\n",
                 empty_storage_allocations, allocation_probe::all_allocations);
    CHECK_EQ(allocation_probe::all_allocations, empty_storage_allocations,
             "75 inline typed entries add no allocation to the real clone path");
    CHECK(ctx.getFullStateJson() == populated->context().getFullStateJson(),
          "typed storage clone preserves JSON/DEBUG_FULLSTATE bytes and key order");
    populated->context().getPet(0).soulmark_storage[11] = 99;
    CHECK_EQ(storage_cast<int>(ctx.getPet(0).soulmark_storage.at(11)), 1,
             "typed storage clone is not an alias");
    CHECK_EQ(ctx.rng().state(), state, "typed storage clone consumes no source RNG");
}
