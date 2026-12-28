#ifndef CLONE_AUDIT_HARNESS_H
#define CLONE_AUDIT_HARNESS_H

#include <entities/pet_factory.h>
#include <entities/soul_mark_manager.h>
#include <entities/suit_manager.h>
#include <fsm/battle_clone.h>
#include <fsm/battle_clone_fields.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>

#include "scenario_harness.h"
#include <memory>

namespace clone_audit {

inline void load_data(char** argv) {
    namespace fs = std::filesystem;
    const auto plugins = fs::absolute(argv[0]).parent_path() / "plugins";
    CHECK(!EffectFactory::getInstance((plugins / "moves_lib").string()).registered_effect_ids().empty(),
          "load the moves plugin from this build");
    CHECK(!SoulMarkManager::getInstance((plugins / "soul_lib").string()).registered_soulmark_ids().empty(),
          "load the soul plugin from this build");
    CHECK(!SuitManager::getInstance((plugins / "suit_lib").string()).registered_suit_ids().empty(),
          "load the suit plugin from this build");
    CHECK(PetFactory::initialize_runtime_data(official_data::kDefaultOfficialDatabasePath), "load the scenario DB");
}

inline void fresh_decision(const BattleContext& ctx) {
    CHECK(ctx.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT && ctx.need_input() &&
              !ctx.finish_flag && !ctx.operation_collected[0] && !ctx.operation_collected[1],
          "expected an untouched round decision");
}

inline const Effect& check_native(const Skills& skill, int id, std::initializer_list<int> args) {
    const auto hit = skill.effectBranches().find(SkillExecResult::HIT);
    CHECK(hit != skill.effectBranches().end() && hit->second.size() == 1, "expected one DB-backed HIT clause");
    const auto& effect = hit->second.front().effect;
    CHECK(effect.id == id && EffectFactory::is_clone_audited(effect) && !Skills::is_parsed_unit_effect(effect) &&
              !effect.args.extra && effect.args.owned_int_args.size() == args.size() + 2 &&
              std::equal(args.begin(), args.end(), effect.args.owned_int_args.begin() + 2),
          "the carrier must execute the audited registered function with the original DB payload");
    return effect;
}

class Source {
    struct Control final : scenario::StubControlBlock, BattleCloneControl {
        const BattleContext* context = nullptr;
        const BattleFsm* engine = nullptr;
        bool clone_source_certified(const BattleContext& ctx, const BattleFsm& fsm) const noexcept override {
            return context == &ctx && engine == &fsm && ctx.control_block_ == this;
        }
    } control_;
    BattleFsm fsm_{false};
    BattleContext context_;

public:
    Source(const std::array<SeerRobot, 2>& robots, unsigned int seed)
        : context_(&control_, robots.data(), false, seed) {
        control_.context = &context_;
        control_.engine = &fsm_;
        context_.enable_tape(true);
        fsm_.run(&context_);
        fresh_decision(context_);
    }

    BattleContext& context() { return context_; }

    void submit(int side, BattleCloneAction action, int index = 0) {
        using Action = BattleFsm::ActionType;
        const Action kind = action == BattleCloneAction::SelectSkill ? Action::SELECT_SKILL :
                            action == BattleCloneAction::ChoosePet ? Action::CHOOSE_PET : Action::NONE;
        CHECK(action != BattleCloneAction::UseMedicine, "fixture does not use medicine");
        const int packet[] = {side, static_cast<int>(kind), index, 0};
        const auto* bytes = reinterpret_cast<const char*>(packet);
        context_.m_buffer.assign(bytes, bytes + sizeof(packet));
        context_.is_empty = false;
        fsm_.run(&context_);
    }

    std::unique_ptr<BattleCloneBranch> clone() {
        std::string error;
        std::lock_guard lock(context_.run_mutex);
        auto branch = BattleClone::owned_at_decision(context_, error);
        CHECK(branch, "the live decision must admit cloning: " << error);
        fresh_decision(branch->context());
        return branch;
    }
};

inline void submit(BattleCloneBranch& branch, int side, BattleCloneAction action, int index = 0) {
    const auto result = branch.submit(side, action, index);
    CHECK(result, result.error);
}

inline void submit(Source& source, int side, BattleCloneAction action, int index = 0) {
    source.submit(side, action, index);
}

struct Checkpoint {
    nlohmann::json state;
    StateTape tape;

    explicit Checkpoint(const BattleContext& ctx)
        : state(nlohmann::json::parse(ctx.getFullStateJson())), tape(ctx.tape_) {
        // These fixtures use engine fields, tickets, or timed nodes, not custom storage.
        CHECK(ctx.plugin_storage.empty(), "expected no battle storage from this effect");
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
            // The bucket map has no iteration-order contract across a clone.
            std::sort(entries.begin(), entries.end());
            state["testBuckets"].push_back({bucket->active_round_count(0), bucket->active_round_count(1),
                                            std::move(entries)});
        }
        state.erase("uuid");
        state["testRng"] = ctx.rng().state();
        state["testCollected"] = ctx.operation_collected;
        state["testFinished"] = ctx.finish_flag;
        CHECK(!tape.overflowed(), "state tape must be complete");
    }

    void matches(const BattleContext& ctx, const char* label) const {
        const Checkpoint actual(ctx);
        CHECK(actual.state == state, label << ": " << nlohmann::json::diff(state, actual.state).dump());
        CHECK(actual.tape.samples() == tape.samples() && actual.tape.next_seq() == tape.next_seq(),
              label << ": state tape differs");
    }
};

inline int count_events(const BattleContext& ctx, std::size_t begin, auto predicate) {
    int count = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (predicate(e)) ++count;
        }
    }
    return count;
}

}  // namespace clone_audit
#endif
