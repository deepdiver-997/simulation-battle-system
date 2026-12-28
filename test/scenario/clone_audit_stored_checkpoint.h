#ifndef CLONE_AUDIT_STORED_CHECKPOINT_H
#define CLONE_AUDIT_STORED_CHECKPOINT_H

#include "clone_audit_harness.h"

#include <algorithm>

#include <map>
#include <optional>

namespace clone_audit {

inline std::optional<int> battle_int_slot(const BattleContext& ctx, int key) {
    const auto it = ctx.plugin_storage.find(key);
    if (it == ctx.plugin_storage.end()) return std::nullopt;
    const auto* value = storage_cast<int>(&it->second);
    if (!value) return std::nullopt;
    return *value;
}

// Storage-aware counterpart to Checkpoint. Fullstate may display only an
// unregistered key, so compare the underlying typed integer slots as well.
struct StoredCheckpoint {
    nlohmann::json state;
    StateTape tape;
    std::map<int, int> integers;

    explicit StoredCheckpoint(const BattleContext& ctx)
        : state(nlohmann::json::parse(ctx.getFullStateJson())), tape(ctx.tape_) {
        for (const auto& robot : ctx.seerRobot) {
            for (const auto& pet : robot.elfPets) {
                CHECK(pet.on_stage_storage.empty() && pet.soulmark_storage.empty(), "expected no pet storage");
            }
        }
        for (const auto* bucket : {&ctx.skills_effects, &ctx.soul_mark_effects, &ctx.suit_effects,
                                   &ctx.passive_effects, &ctx.updater_effects}) {
            auto entries = nlohmann::json::array();
            for (const auto& [timing, sides] : bucket->all()) {
                for (int side = 0; side < 2; ++side) {
                    for (const auto& [key, node] : sides[side]) {
                        const auto& e = *node.getEffect();
                        entries.push_back({static_cast<int>(timing), side, key, e.id, node.owner(), node.source_id_,
                                           node.valid_id_, node.once_, static_cast<int>(node.scope_),
                                           node.getRegisteredRound(), node.getDurationRounds(), e.args.owned_int_args});
                    }
                }
            }
            std::sort(entries.begin(), entries.end());
            state["testBuckets"].push_back({bucket->active_round_count(0), bucket->active_round_count(1),
                                            std::move(entries)});
        }
        state.erase("uuid");
        state["testRng"] = {ctx.rng().state(), ctx.rng().draw_count()};
        state["testInput"] = {static_cast<int>(ctx.currentState), ctx.roundCount, ctx.current_player_id_,
                              ctx.need_input(), ctx.operation_collected,
                              static_cast<int>(ctx.first_submitted_side), ctx.failed_attempts, ctx.finish_flag};
        CHECK(!tape.overflowed(), "state tape must be complete");
        for (const auto& [key, value] : ctx.plugin_storage) {
            const auto* integer = storage_cast<int>(&value);
            CHECK(integer, "unexpected non-int battle storage at key " << key);
            integers.emplace(key, *integer);
        }
    }

    void matches(const BattleContext& ctx, const char* label) const {
        const StoredCheckpoint actual(ctx);
        CHECK(actual.state == state, label << ": " << nlohmann::json::diff(state, actual.state).dump());
        CHECK(actual.tape.samples() == tape.samples() && actual.tape.next_seq() == tape.next_seq(),
              label << ": state tape differs");
        CHECK_EQ(actual.integers.size(), integers.size(), label << ": integer slot count differs");
        for (const auto& [key, value] : integers) {
            const auto it = actual.integers.find(key);
            CHECK(it != actual.integers.end() && it->second == value,
                  label << ": exact typed battle storage differs at key " << key);
        }
    }
};

}  // namespace clone_audit
#endif
