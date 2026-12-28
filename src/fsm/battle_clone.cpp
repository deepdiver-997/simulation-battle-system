#include <fsm/battle_clone.h>

#include <db/official_data_repository.h>
#include <fsm/battleContext.h>
#include <fsm/battle_clone_fields.h>
#include <fsm/battleFsm.h>
#include <fsm/iControlBlock.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utils/flat_storage.h>
#include <array>
#include <atomic>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <string_view>
#include <typeinfo>
#include <unordered_map>
#include <utility>

namespace {
class BranchControl final : public IControlBlock, public BattleCloneControl {
public:
    BranchControl(const BattleFsm& fsm, const std::unique_ptr<BattleContext>& context)
        : fsm_(fsm), context_(context) {}

    bool clone_source_certified(const BattleContext& ctx, const BattleFsm& fsm) const noexcept override {
        return context_.get() == &ctx && &fsm_ == &fsm;
    }
    void wait_for_input(BattleContext*) override {}
    void async_write(int, const std::string& message, BattleContext*, BattleFsm*) override {
        if (error.empty()) error = message;
    }
    void on_fsm_paused(BattleContext*) override {}
    void store_step_payload(std::unique_ptr<StepPayload> payload) noexcept override {
        step_payload_ = std::move(payload);
    }
    std::unique_ptr<StepPayload> take_step_payload() noexcept override {
        return std::move(step_payload_);
    }

    std::string error;
private:
    const BattleFsm& fsm_;
    const std::unique_ptr<BattleContext>& context_;
    std::unique_ptr<StepPayload> step_payload_;
};

bool valid_roster_slots(const BattleContext& ctx) {
    return ctx.on_stage[0] >= 0 && ctx.on_stage[0] < 6 &&
           ctx.on_stage[1] >= 0 && ctx.on_stage[1] < 6;
}

bool owns_args(const EffectArgs& args) {
    // EffectArgs copies its vectors and rebinds the views, but does not own extra.
    const auto owns = [](const auto* view, int count, const auto& backing) {
        return count >= 0 && static_cast<std::size_t>(count) == backing.size() &&
               view == (backing.empty() ? nullptr : backing.data());
    };
    return !args.extra && owns(args.int_args, args.int_count, args.owned_int_args) &&
           owns(args.vec_offsets, args.vec_count, args.owned_vec_offsets) &&
           owns(args.vec_sizes, args.vec_count, args.owned_vec_sizes);
}

bool has_no_parsed_unit(const EffectArgs& args) {
    return !args.parsed_unit.program && args.parsed_unit.root_index == -1;
}

bool owns_integer_args(const EffectArgs& args) {
    return owns_args(args) && has_no_parsed_unit(args) && args.vec_count == 0;
}

bool cloneable_priority_effect(const Effect& effect) {
    return Skills::is_base_priority_effect(effect) && owns_args(effect.args) &&
           has_no_parsed_unit(effect.args);
}

bool cloneable_skill_effect(const Effect& effect) {
    if (!owns_args(effect.args)) return false;
    if (Skills::is_parsed_unit_effect(effect)) return true;
    return has_no_parsed_unit(effect.args) && EffectFactory::is_clone_audited(effect);
}

bool check_storage(const FlatStorage& storage, std::string_view name,
                   std::string& error) {
    for (const auto& [key, value] : storage) {
        // Construction canonicalizes precisely the existing seven allowed alternatives.
        // Runtime opaque slots keep plugin types valid without expanding clone admission.
        if (!value.is_opaque()) continue;
        const auto& type = value.type();
        error = std::string(name) + "[" + std::to_string(key) + "]: unverified payload " + type.name();
        return false;
    }
    return true;
}

bool check_roster(const BattleContext& ctx, std::string& error) {
    for (int side = 0; side < 2; ++side) {
        const auto& roster = ctx.seerRobot[side].elfPets;
        for (std::size_t slot = 0; slot < roster.size(); ++slot) {
            const auto& pet = roster[slot];
            const auto path = [&] { return "pet " + std::to_string(side) + ":" + std::to_string(slot) + " "; };
            if (!check_storage(pet.soulmark_storage, "soulmark_storage", error) ||
                !check_storage(pet.on_stage_storage, "on_stage_storage", error)) {
                error = path() + error;
                return false;
            }
            const auto& soul = pet.soulMark;
            const bool has_program = soul.has_program_ || !soul.program_.empty();
            if (!owns_args(soul.args) || !has_no_parsed_unit(soul.args) || soul.effect ||
                soul.hooks_.on_enter || soul.hooks_.on_exit || !soul.window_anchor_round_.empty() ||
                (has_program && (!owns_integer_args(soul.args) || !soul.is_clone_audited(pet.id) ||
                    std::count_if(roster.begin(), roster.end(), [&](const auto& other) {
                        return other.soulMark.id == soul.id;
                    }) != 1))) {
                error = path() + "has unverified soul mark or arguments";
                return false;
            }
            for (const auto& skill : pet.skills) {
                if (!skill.carryEffects.empty() || !skill.arg_overrides_.empty() || !skill.disabled_.empty()) {
                    error = path() + "skill " + std::to_string(skill.id) + " has unverified effects or load state";
                    return false;
                }
                for (const auto& branch : skill.effectBranches()) {
                    for (const auto& node : branch.second) {
                        if (!cloneable_skill_effect(node.effect)) {
                            error = path() + "skill " + std::to_string(skill.id) + " has an unverified branch effect";
                            return false;
                        }
                    }
                }
                for (const auto& node : skill.selection_effects()) {
                    if (node.registerState != State::BATTLE_FIRST_MOVE_RIGHT ||
                        !cloneable_priority_effect(node.effect)) {
                        error = path() + "skill " + std::to_string(skill.id) + " has unverified selection effects";
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

enum class TimedAdmission { Skill, Soul, Updater, Reject };

bool cloneable_soul_node(const BattleContext& ctx, State state, int side, std::uint64_t key,
                         const ContinuousEffect& effect, TimedAdmission kind) {
    const Effect& data = *effect.getEffect();
    const auto& args = data.args;
    if (effect.source_id_ <= 0 || timed_effect_key(effect) != key || effect.owner() != side ||
        effect.getTriggerState() != state || effect.getDurationRounds() != -1 || effect.once_ ||
        effect.kind_ != EffectKind::GENERIC || data.owner != side || data.priority != 0 ||
        data.left_round != -1 || !owns_integer_args(args) || args.int_count < 2 ||
        args.int_args[0] != side) return false;

    // The roster has already been audited. Find the unique source without a
    // live/on-stage filter: parked refreshers and stale stage entries are copied as-is.
    const auto& roster = ctx.seerRobot[side].elfPets;
    const auto host = std::find_if(roster.begin(), roster.end(), [&](const auto& pet) {
        return pet.soulMark.id == effect.source_id_;
    });
    if (host == roster.end() || !host->soulMark.has_program_) return false;
    const auto& soul = host->soulMark;

    if (kind == TimedAdmission::Updater) {
        return state == State::BATTLE_ROUND_COMPLETION && effect.scope_ == EffectScope::TEAM &&
               data.id == soul.id && args.int_count == 2 && args.int_args[1] == soul.id &&
               SoulMark::is_standard_updater(data.logic);
    }

    const auto host_slot = std::distance(roster.begin(), host);
    // An old entry may remain until bucket cleanup, but it must not execute
    // as a live STAGE node while another pet occupies the active slot.
    if (effect.valid_id_ == ctx.round_effect_valid_id[side] && ctx.on_stage[side] != host_slot)
        return false;
    const auto& node = soul.program_.front();
    const auto& raw = soul.args.owned_int_args;
    const auto tail = raw.begin() + std::min<std::size_t>(2, raw.size());
    return state == node.trigger_state && effect.scope_ == EffectScope::ON_STAGE &&
           data.id == static_cast<std::int64_t>(soul.id) * 100 && data.logic == node.effect_fn &&
           args.int_count >= 3 && args.int_args[1] == 1 - side &&
           args.int_args[2] == std::distance(roster.begin(), host) &&
           std::equal(tail, raw.end(), args.owned_int_args.begin() + 3, args.owned_int_args.end());
}

template<class T> void assign(T& dst, const T& src) { dst = src; }
template<class T, std::size_t N> void assign(T (&dst)[N], const T (&src)[N]) {
    for (std::size_t i = 0; i < N; ++i) assign(dst[i], src[i]);
}

// The blueprint owns its copied values and is consumed exactly once. In
// particular, C arrays of vectors must transfer their allocations here rather
// than deep-copying attack_boost_grants/extra_spirits a second time.
template<class T> void move_assign(T& dst, T& src) { dst = std::move(src); }
template<class T, std::size_t N> void move_assign(T (&dst)[N], T (&src)[N]) {
    for (std::size_t i = 0; i < N; ++i) move_assign(dst[i], src[i]);
}

// ── MUT 分段开关（测试专用，见 battle_clone_fields.h）──────────────────────
// 生产路径恒为 -1：materialize 每个条目只多一次 relaxed load + 比较，行为逐位不变。
std::atomic<int> g_blueprint_mut_skip{-1};
bool bc_mut_active(int ordinal) {
    return g_blueprint_mut_skip.load(std::memory_order_relaxed) == ordinal;
}

// ── 克隆蓝图（BATTLE_CLONE_FIELDS 单源表展开，见 battle_clone_fields.h）────
// 组件载荷映射：默认 = 源成员自身类型；rule_center_/event_center_ 用裁剪载荷——
// 只装 clone 实际转移的内态（票表/游标/watcher 表），避免整类赋值夹带未审计状态
//（pending_/draining_/sink_ 由副本自己的运行时决定，不入蓝图）。
#define BC_PAYLOAD(name) BC_PAYLOAD_##name
#define BC_PAYLOAD_skills_effects        decltype(std::declval<const BattleContext&>().skills_effects)
#define BC_PAYLOAD_soul_mark_effects     decltype(std::declval<const BattleContext&>().soul_mark_effects)
#define BC_PAYLOAD_suit_effects          decltype(std::declval<const BattleContext&>().suit_effects)
#define BC_PAYLOAD_passive_effects       decltype(std::declval<const BattleContext&>().passive_effects)
#define BC_PAYLOAD_updater_effects       decltype(std::declval<const BattleContext&>().updater_effects)
#define BC_PAYLOAD_death_cleanup_effects decltype(std::declval<const BattleContext&>().death_cleanup_effects)
#define BC_PAYLOAD_damage_pipeline_      decltype(std::declval<const BattleContext&>().damage_pipeline_)
#define BC_PAYLOAD_pink_damage_pipeline_ decltype(std::declval<const BattleContext&>().pink_damage_pipeline_)
#define BC_PAYLOAD_tape_                 decltype(std::declval<const BattleContext&>().tape_)
#define BC_PAYLOAD_ws                    decltype(std::declval<const BattleContext&>().ws)
#define BC_PAYLOAD_trait_state_          decltype(std::declval<const BattleContext&>().trait_state_)
#define BC_PAYLOAD_anomaly_view_layers   decltype(std::declval<const BattleContext&>().anomaly_view_layers)
#define BC_PAYLOAD_effect_arg_faults     decltype(std::declval<const BattleContext&>().effect_arg_faults)
#define BC_PAYLOAD_rule_center_          BcRuleCenterPayload
#define BC_PAYLOAD_event_center_         BcEventCenterPayload

struct BcRuleCenterPayload {
    std::vector<RuleTicket> all_;
    int next_source_id_ = 0;
    int round_count_[2] = {0, 0};
};

struct BcEventCenterPayload {
    std::unordered_map<int, EventWatcher> watchers_;
    std::unordered_map<EventType, std::vector<int>> by_type_;
    int next_id_ = 0;
    bool defeat_effects_suppressed[2] = {false, false};
};

// 蓝图成员类型 = 源成员的 decltype（C 数组经 decltype 保形）；组件 = 载荷映射。
// 新增 BattleContext 字段必须登记进 BATTLE_CLONE_FIELDS，否则 manifest 闸红；
// 表里登记的成员若在 battleContext.h 被改名/删除，这里的 decltype 直接编译失败。
struct CloneBlueprint {
#define BC_MEMBER_(name, kind)      BC_MEMBER_##kind(name)
#define BC_MEMBER_Scalar(name)      decltype(std::declval<const BattleContext&>().name) name;
#define BC_MEMBER_CArray(name)      decltype(std::declval<const BattleContext&>().name) name;
#define BC_MEMBER_StdArray(name)    decltype(std::declval<const BattleContext&>().name) name;
#define BC_MEMBER_Vector(name)      decltype(std::declval<const BattleContext&>().name) name;
#define BC_MEMBER_String(name)      decltype(std::declval<const BattleContext&>().name) name;
#define BC_MEMBER_MapAny(name)      decltype(std::declval<const BattleContext&>().name) name;
#define BC_MEMBER_Component(name)   BC_PAYLOAD(name) name;
    BATTLE_CLONE_FIELDS(BC_MEMBER_)
#undef BC_MEMBER_
#undef BC_MEMBER_Scalar
#undef BC_MEMBER_CArray
#undef BC_MEMBER_StdArray
#undef BC_MEMBER_Vector
#undef BC_MEMBER_String
#undef BC_MEMBER_MapAny
#undef BC_MEMBER_Component
};
}

void battle_clone_test_set_materialize_skip(int ordinal) {
    g_blueprint_mut_skip.store(ordinal, std::memory_order_relaxed);
}

std::string compare_battle_mirror_step(const BattleContext& source, const BattleContext& shadow,
                                       const BattleCloneResult& primary, const BattleCloneResult& replay,
                                       bool include_pending_input) {
    if (primary.ok != replay.ok || primary.error != replay.error) {
        return "submit result differs (primary: " + (primary.ok ? "ok" : primary.error) +
               "; shadow: " + (replay.ok ? "ok" : replay.error) + ")";
    }
    if (source.currentState != shadow.currentState || source.roundCount != shadow.roundCount ||
        source.current_player_id_ != shadow.current_player_id_ ||
        (include_pending_input && source.need_input() != shadow.need_input()) ||
        source.operation_collected != shadow.operation_collected ||
        source.first_submitted_side != shadow.first_submitted_side ||
        source.failed_attempts != shadow.failed_attempts) {
        return "decision state differs";
    }
    if (source.finish_flag != shadow.finish_flag ||
        source.finish_alive_snapshot[0] != shadow.finish_alive_snapshot[0] ||
        source.finish_alive_snapshot[1] != shadow.finish_alive_snapshot[1]) {
        return "terminal state differs";
    }
    if (source.rng().state() != shadow.rng().state()) return "battle RNG differs";
    if (source.tape_.overflowed() || shadow.tape_.overflowed()) return "event tape reached its sample limit";

    const auto& a = source.tape_.samples();
    const auto& b = shadow.tape_.samples();
    const auto [left, right] = std::mismatch(a.begin(), a.end(), b.begin(), b.end());
    if (left != a.end() && right != b.end()) {
        return "event tape differs at sample " + std::to_string(left->seq) +
               " (state " + std::to_string(left->state) + ")";
    }
    if (left != a.end() || right != b.end() || source.tape_.next_seq() != shadow.tape_.next_seq()) {
        return "event tape length differs at sample " +
               std::to_string(left != a.end() ? left->seq : right != b.end() ? right->seq : source.tape_.next_seq());
    }
    const auto source_json = source.getFullStateJson(include_pending_input);
    const auto shadow_json = shadow.getFullStateJson(include_pending_input);
    if (source_json != shadow_json) {
        // Rebuilt containers can emit equivalent JSON objects in a different key
        // order. Array order and field values still have to match exactly.
        const auto lhs = nlohmann::json::parse(source_json, nullptr, false);
        const auto rhs = nlohmann::json::parse(shadow_json, nullptr, false);
        if (lhs.is_discarded() || rhs.is_discarded() || lhs != rhs) return "diagnostic snapshot differs";
    }
    return {};
}

struct BattleCloneBranch::Impl {
    BattleFsm fsm{false};
    std::unique_ptr<BattleContext> battle;
    BranchControl control{fsm, battle};
    // currentState alone cannot distinguish entry from a handler that threw halfway through.
    bool at_move_right_entry = false;

    ~Impl() { battle.reset(); }  // Keep control alive through context destruction.

    BattleCloneResult run_and_capture(bool one_state = false) {
        at_move_right_entry = false;
        control.error.clear();
        const auto before = battle->currentState;
        const bool dispatched = fsm.run_loop(battle.get(), one_state);
        const auto& error = control.error;
        const auto& replay = battle->binary_chance_replay;
        // A clean replay can reach the entry, but its resolver must be detached
        // before clone() can copy the battle.
        at_move_right_entry = one_state && dispatched && error.empty() &&
                              (!replay || !replay->control_error) && before != battle->currentState &&
                              battle->currentState == State::BATTLE_FIRST_MOVE_RIGHT;
        return {error.empty(), error};
    }
};

BattleCloneBranch::BattleCloneBranch(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
BattleCloneBranch::~BattleCloneBranch() = default;

std::unique_ptr<BattleCloneBranch> BattleCloneBranch::start_local(
    const SeerRobot* robots, unsigned int seed, int max_rounds,
    bool effect_arg_fail_fast, std::string& error) {
    auto impl = std::make_unique<Impl>();
    impl->battle = std::make_unique<BattleContext>(&impl->control, robots, false, seed);
    if (impl->control.error.empty()) {
        impl->battle->max_rounds = max_rounds;
        impl->battle->effect_arg_fail_fast = effect_arg_fail_fast;
        impl->fsm.run(impl->battle.get());
    }
    error = std::move(impl->control.error);
    if (!error.empty()) return nullptr;
    return std::unique_ptr<BattleCloneBranch>(new BattleCloneBranch(std::move(impl)));
}

BattleContext& BattleCloneBranch::context() noexcept { return *impl_->battle; }
const BattleContext& BattleCloneBranch::context() const noexcept { return *impl_->battle; }
const BattleFsm& BattleCloneBranch::fsm() const noexcept { return impl_->fsm; }

std::unique_ptr<BattleCloneBranch> BattleCloneBranch::clone(std::string& error) const {
    auto& ctx = *impl_->battle;
    std::lock_guard lock(ctx.run_mutex);
    return BattleClone::owned_from_pause(ctx, impl_->at_move_right_entry, error);
}

BattleCloneResult BattleCloneBranch::run() { return advance(false); }
BattleCloneResult BattleCloneBranch::step() { return advance(true); }

BattleCloneResult BattleCloneBranch::advance(bool one_state) {
    impl_->at_move_right_entry = false;
    auto& ctx = context();
    if (!valid_roster_slots(ctx)) return {false, "invalid active pet slot"};
    if (!ctx.is_empty) {
        std::string error;
        if (ctx.finish_flag || (ctx.currentState != State::OPERATION_CHOOSE_SKILL_MEDICAMENT &&
                                ctx.currentState != State::CHOOSE_AFTER_DEATH)) {
            error = "input supplied outside a decision point";
        } else if (ctx.m_buffer.size() < 4 * sizeof(int)) {
            // 缓冲区是 FIFO：只预检队首一包，后面若还排着包交给 FSM 按序解析。
            error = "invalid input length";
        } else {
            int player;
            std::memcpy(&player, ctx.m_buffer.data(), sizeof(player));
            if (player < 0 || player > 1) error = "invalid player id";
            else if (ctx.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT &&
                     ctx.operation_collected[player]) error = "action already submitted";
        }
        if (!error.empty()) {
            ctx.clear_input();
            return {false, std::move(error)};
        }
    }
    return impl_->run_and_capture(one_state);
}

BattleCloneResult BattleCloneBranch::replay_room_input(std::string_view input) {
    auto& ctx = context();
    if (input.size() != 4 * sizeof(int)) return {false, "invalid input length"};
    if (!valid_roster_slots(ctx) || ctx.finish_flag || !ctx.need_input())
        return {false, "branch is not waiting for input"};

    int packet[4];
    std::memcpy(packet, input.data(), sizeof(packet));
    ctx.push_input(packet);
    return impl_->run_and_capture();
}

BattleCloneResult BattleCloneBranch::submit(int player, BattleCloneAction action, int index) {
    return submit_action(player, action, index, false);
}

BattleCloneResult BattleCloneBranch::step(int player, BattleCloneAction action, int index) {
    return submit_action(player, action, index, true);
}

BattleCloneResult BattleCloneBranch::submit_action(
    int player, BattleCloneAction action, int index, bool one_state) {
    auto& ctx = context();
    if (player < 0 || player > 1) return {false, "invalid player id"};
    if (!valid_roster_slots(ctx) || ctx.finish_flag || !ctx.need_input())
        return {false, "branch is not waiting for input"};
    if (ctx.currentState == State::CHOOSE_AFTER_DEATH && action != BattleCloneAction::ChoosePet)
        return {false, "death replacement requires a pet"};
    if (ctx.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT && ctx.operation_collected[player])
        return {false, "action already submitted"};

    using Action = BattleFsm::ActionType;
    Action engine_action;
    switch (action) {
        case BattleCloneAction::ChoosePet:
            if (index < 0 || index >= 6) return {false, "invalid pet index"};
            engine_action = Action::CHOOSE_PET;
            break;
        case BattleCloneAction::SelectSkill:
            if (index < 0 || index >= 5) return {false, "invalid skill index"};
            engine_action = Action::SELECT_SKILL;
            break;
        case BattleCloneAction::UseMedicine: {
            const auto& stock = ctx.seerRobot[player].medicines;
            if (index < 0 || static_cast<std::size_t>(index) >= stock.size())
                return {false, "invalid medicine index"};
            const auto item = std::next(stock.begin(), index);
            const int slot = ctx.on_stage[player];
            if (item->second <= 0 || ctx.getPet(player).hp() <= 0 || ctx.is_death_registered(player, slot) ||
                !official_data::OfficialDataStore::instance().repository().load_battle_item(item->first))
                return {false, "medicine is not usable"};
            engine_action = Action::USE_MEDICINE;
            break;
        }
        case BattleCloneAction::Skip:
            engine_action = Action::NONE;
            break;
        default: return {false, "invalid action"};
    }
    const int packet[] = {player, static_cast<int>(engine_action), index, 0};
    ctx.push_input(packet);
    return advance(one_state);
}

std::unique_ptr<BattleCloneBranch> BattleClone::owned_at_decision(
    const BattleContext& source, std::string& error) {
    return owned_from_pause(source, false, error);
}

std::unique_ptr<BattleCloneBranch> BattleClone::owned_from_pause(
    const BattleContext& source, bool at_move_right_entry, std::string& error) {
    const auto fail = [&](const char* message) -> std::unique_ptr<BattleCloneBranch> {
        error = message;
        return nullptr;
    };
    if (source.binary_chance_replay) return fail("source has an active binary chance replay");
    const auto* controller = dynamic_cast<const BattleCloneControl*>(source.control_block_);
    const auto* fsm = source.m_fsm;
    if (!fsm || !controller || !controller->clone_source_certified(source, *fsm))
        return fail("source controller cannot certify a paused battle");
    // An entry certificate is private to a synchronous branch. Room and training
    // roots still use the original input-only contract.
    const bool at_handler_entry = at_move_right_entry &&
        source.currentState == State::BATTLE_FIRST_MOVE_RIGHT && source.is_empty && source.m_buffer.empty();
    if (!valid_roster_slots(source) || source.finish_flag || source.debug_step_mode ||
        !source.breakpoints.empty())
        return fail("source is not at a stable input decision");
    const bool at_input = source.need_input() &&
        !(source.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT &&
          source.operation_collected[0] && source.operation_collected[1]);
    if (!at_input && !at_handler_entry)
        return fail("source is not at a stable input decision or supported handler entry");

    // Value-copying a callback or std::any does not prove independence: it
    // may contain a pointer or a capture into the original battle.
    if (source.on_finish || !source.death_interceptors.empty() || !source.invalid_skill_damage_hooks.empty() ||
        !source.lethal_damage_hooks_[0].empty() || !source.lethal_damage_hooks_[1].empty() ||
        source.lethal_damage_dispatch_[0].active || source.lethal_damage_dispatch_[1].active ||
        source.ws.combo_count_resolver[0] || source.ws.combo_count_resolver[1] ||
        source.ws.combo_hit_hook[0] || source.ws.combo_hit_hook[1])
        return fail("source contains an unverified battle callback");
    if (!check_storage(source.plugin_storage, "plugin_storage", error) || !check_roster(source, error))
        return nullptr;

    const auto& events = source.event_center_;
    if (events.draining_ || !events.pending_.empty())
        return fail("source contains pending or in-flight events");
    for (const auto& [id, watcher] : events.watchers_) {
        if (!watcher.clone_copyable) {
            error = "source contains an unverified watcher (id " + std::to_string(id) + ")";
            return nullptr;
        }
    }
    if (events.sink_ != source.tape_.event_sink())
        return fail("source has an external event sink");
    const auto& rules = source.rule_center_;
    for (const auto& ticket : rules.all_) {
        if (ticket.condition || ticket.pool_mod || ticket.anomaly_condition || ticket.anomaly_roll)
            return fail("source contains an unverified rule callback");
    }

    // Assemble a new owner rather than rerunning battle initialization. Copy
    // the RNG cursor, not the original seed, and bind to the branch's own FSM.
    auto branch = std::make_unique<BattleCloneBranch::Impl>();
    // P2：处理函数表已静态化（进程级 constexpr，见 battleFsm.h）——"源 FSM 用了
    // 非默认表"不再可能（addStateAction 零调用者已删，实例无表可改），原整表比较
    // 退化为共享表标识（恒真），比较本身随之取消；调试标志照常逐位搬运。
    branch->fsm.id_debug = fsm->id_debug;
    branch->fsm.verbose_trace_ = fsm->verbose_trace_;
    branch->fsm.log_mode_ = fsm->log_mode_;

    // ── build：把可复制的对局状态一次性装配进蓝图（准入已全过，此后无失败路径）──
    // 蓝图 = 单源字段表（battle_clone_fields.h）展开的稠密快照：组件进专用载荷，
    // 值字段进标量区。materialize 消费这份独占蓝图，不回读或移动源对局。
    CloneBlueprint bp;

    // Keep effect lifetimes and bucket keys. P2：节点 = ContinuousEffect 值（共享
    // 不可变核 + 逐实例元数据）→ 拷贝 = 共享核指针 + 几十字节元数据。
    // R10 准入（原 r12 线）：魂印桶只放行经审计的常驻 STAGE 首节点程序，
    // 更新器桶只放行标准刷新节点；suit/passive 仍然整桶拒绝。
    const auto copy_bucket = [&](const TimedBucket& in, TimedBucket& out, TimedAdmission kind) {
        for (const auto& [state, sides] : in.buckets_) {
            auto& buckets = out.buckets_[state];
            for (int side = 0; side < 2; ++side) {
                for (const auto& [key, effect] : sides[side]) {
                    if (kind == TimedAdmission::Reject) return false;
                    if (kind == TimedAdmission::Skill) {
                        const Effect& data = *effect.getEffect();
                        if (!cloneable_skill_effect(data) &&
                            !(state == State::BATTLE_FIRST_MOVE_RIGHT && cloneable_priority_effect(data))) return false;
                    } else if (!cloneable_soul_node(source, state, side, key, effect, kind)) {
                        return false;
                    }
                    buckets[side].emplace(key, effect);
                }
            }
        }
        out.next_anonymous_key_ = in.next_anonymous_key_;
        assign(out.active_round_count_, in.active_round_count_);
        return true;
    };
    if (!copy_bucket(source.skills_effects, bp.skills_effects, TimedAdmission::Skill) ||
        !copy_bucket(source.soul_mark_effects, bp.soul_mark_effects, TimedAdmission::Soul) ||
        !copy_bucket(source.suit_effects, bp.suit_effects, TimedAdmission::Reject) ||
        !copy_bucket(source.passive_effects, bp.passive_effects, TimedAdmission::Reject) ||
        !copy_bucket(source.death_cleanup_effects, bp.death_cleanup_effects, TimedAdmission::Reject) ||
        !copy_bucket(source.updater_effects, bp.updater_effects, TimedAdmission::Updater))
        return fail("source contains an unverified timed effect or effect arguments");
    // Pipeline copy helpers enforce their own callback allowlists.
    if (!source.damage_pipeline_.clone_into(bp.damage_pipeline_))
        return fail("source contains an unverified red-damage callback");
    if (!source.pink_damage_pipeline_.clone_into(bp.pink_damage_pipeline_))
        return fail("source contains an unverified pink-damage callback");

    // Preserve ticket/watcher IDs and their allocation cursors: other battle
    // state may already refer to them. Do not replay registration side effects.
    bp.rule_center_.all_ = rules.all_;
    bp.rule_center_.next_source_id_ = rules.next_source_id_;
    assign(bp.rule_center_.round_count_, rules.round_count_);
    bp.tape_ = source.tape_;
    // The copied tape keeps sequence/history; future delivery must target the
    // branch's own tape. No pending event crosses the checkpoint.
    bp.event_center_.watchers_ = events.watchers_;
    bp.event_center_.by_type_ = events.by_type_;
    bp.event_center_.next_id_ = events.next_id_;
    assign(bp.event_center_.defeat_effects_suppressed, events.defeat_effects_suppressed);

    // Aliases into ws and roster were bound by the constructor. Do not copy the
    // source controller, mutex or external callbacks into the branch.
    bp.ws = source.ws;
    assign(bp.trait_state_, source.trait_state_);
    bp.anomaly_view_layers = source.anomaly_view_layers;
    bp.effect_arg_faults = source.effect_arg_faults;

    // 值字段（稠密标量区）：同一张表生成，逐位赋值。
#define BC_STORE_(name, kind)        BC_STORE_##kind(name)
#define BC_STORE_Scalar(name)        bp.name = source.name;
#define BC_STORE_CArray(name)        assign(bp.name, source.name);
#define BC_STORE_StdArray(name)      bp.name = source.name;
#define BC_STORE_Vector(name)        bp.name = source.name;
#define BC_STORE_String(name)        bp.name = source.name;
#define BC_STORE_MapAny(name)        bp.name = source.name;
#define BC_STORE_Component(name)     /* 组件走上方专用写手装配进蓝图载荷 */
    BATTLE_CLONE_FIELDS(BC_STORE_)
#undef BC_STORE_
#undef BC_STORE_Scalar
#undef BC_STORE_CArray
#undef BC_STORE_StdArray
#undef BC_STORE_Vector
#undef BC_STORE_String
#undef BC_STORE_MapAny
#undef BC_STORE_Component

    // ── materialize：把蓝图物化进新分支（无失败路径）────────────────────────
    // RNG 位点照旧（构造函数拷贝游标）；roster 由构造函数拷入——克隆优化 P1 后
    // Skills 拷贝只搬 SharedSkillBody 的 shared_ptr（同一对象语义，准入校验已在
    // 上方 check_roster 全跑过），roster 段零节点拷贝；可变面（pp/maxPP/is_locked/
    // usabilityEffects）按 pet 实例值拷贝，绝不共享。组件按表序接管/重绑
    //（event_center_ 的 sink 依赖 tape_ 先落位）。MUT 分段开关仅测试用，生产恒为 -1。
    branch->battle.reset(new BattleContext(&branch->control, source.seerRobot, source.rng()));
    auto& dst = *branch->battle;
    dst.m_fsm = &branch->fsm;
    branch->at_move_right_entry = at_handler_entry;

    const auto load_skills_effects = [&](BattleContext& d, TimedBucket& p) {
        d.skills_effects = std::move(p);
    };
    const auto load_soul_mark_effects = [&](BattleContext& d, TimedBucket& p) {
        d.soul_mark_effects = std::move(p);
    };
    const auto load_suit_effects = [&](BattleContext& d, TimedBucket& p) {
        d.suit_effects = std::move(p);
    };
    const auto load_passive_effects = [&](BattleContext& d, TimedBucket& p) {
        d.passive_effects = std::move(p);
    };
    const auto load_updater_effects = [&](BattleContext& d, TimedBucket& p) {
        d.updater_effects = std::move(p);
    };
    const auto load_death_cleanup_effects = [&](BattleContext& d, TimedBucket& p) {
        d.death_cleanup_effects = std::move(p);
    };
    const auto load_damage_pipeline_ = [&](BattleContext& d, DamagePipeline& p) {
        // build 已验证全条目 clone_copyable；此处是桶整体移交（move），不可能失败。
        p.hand_off(d.damage_pipeline_);
    };
    const auto load_pink_damage_pipeline_ = [&](BattleContext& d, PinkDamagePipeline& p) {
        p.hand_off(d.pink_damage_pipeline_);
    };
    const auto load_rule_center_ = [&](BattleContext& d, BcRuleCenterPayload& p) {
        d.rule_center_.all_ = std::move(p.all_);
        d.rule_center_.next_source_id_ = p.next_source_id_;
        assign(d.rule_center_.round_count_, p.round_count_);
    };
    const auto load_tape_ = [&](BattleContext& d, StateTape& p) {
        d.tape_ = std::move(p);
    };
    const auto load_event_center_ = [&](BattleContext& d, BcEventCenterPayload& p) {
        d.event_center_.watchers_ = std::move(p.watchers_);
        d.event_center_.by_type_ = std::move(p.by_type_);
        d.event_center_.next_id_ = p.next_id_;
        assign(d.event_center_.defeat_effects_suppressed, p.defeat_effects_suppressed);
        // The copied tape keeps sequence/history; future delivery must target it,
        // not the source tape's sink. No pending event crosses the checkpoint.
        d.event_center_.sink_ = d.tape_.event_sink();
    };
    const auto load_ws = [&](BattleContext& d, BattleWorkspace& p) {
        d.ws = std::move(p);
    };
    const auto load_trait_state_ = [&](BattleContext& d, TraitState (&p)[2]) {
        d.trait_state_[0] = std::move(p[0]);
        d.trait_state_[1] = std::move(p[1]);
    };
    const auto load_anomaly_view_layers = [&](BattleContext& d,
                                              std::vector<BattleContext::AnomalyViewEntry>& p) {
        d.anomaly_view_layers = std::move(p);
    };
    const auto load_effect_arg_faults = [&](BattleContext& d, std::vector<BattleContext::EffectArgFault>& p) {
        d.effect_arg_faults = std::move(p);
    };

#define BC_LOAD_(name, kind)     BC_LOAD_##kind(name)
#define BC_LOAD_Scalar(name) \
    if (!bc_mut_active(static_cast<int>(BattleCloneFieldOrdinal::name))) dst.name = std::move(bp.name);
#define BC_LOAD_CArray(name) \
    if (!bc_mut_active(static_cast<int>(BattleCloneFieldOrdinal::name))) move_assign(dst.name, bp.name);
#define BC_LOAD_StdArray(name)   BC_LOAD_Scalar(name)
#define BC_LOAD_Vector(name)     BC_LOAD_Scalar(name)
#define BC_LOAD_String(name)     BC_LOAD_Scalar(name)
#define BC_LOAD_MapAny(name)     BC_LOAD_Scalar(name)
#define BC_LOAD_Component(name) \
    if (!bc_mut_active(static_cast<int>(BattleCloneFieldOrdinal::name))) load_##name(dst, bp.name);
    BATTLE_CLONE_FIELDS(BC_LOAD_)
#undef BC_LOAD_
#undef BC_LOAD_Scalar
#undef BC_LOAD_CArray
#undef BC_LOAD_StdArray
#undef BC_LOAD_Vector
#undef BC_LOAD_String
#undef BC_LOAD_MapAny
#undef BC_LOAD_Component
    error.clear();
    return std::unique_ptr<BattleCloneBranch>(new BattleCloneBranch(std::move(branch)));
}
