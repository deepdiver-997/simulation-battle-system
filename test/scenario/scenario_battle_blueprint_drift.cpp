// 克隆蓝图漂移哨兵：从 BATTLE_CLONE_FIELDS（include/fsm/battle_clone_fields.h）同一张
// X-macro 表生成逐字段用例——源写哨兵值 → build → materialize → 逐字段断言相等；
// 负例（MUT 分段开关）：逐条目让 materialize 跳过该字段的写入，逐字段断言必须转红。
//
// 口径依据：
//   · 正例 = 克隆契约的逐位等价面（owned_from_pause 复制的全部对局状态）；
//   · 负例 = MUT 纪律的常驻化：battle_clone.cpp 的 MUT 分段开关
//     （battle_clone_test_set_materialize_skip，生产恒 -1）按表序号跳过单条物化，
//     正例绿 + 每个可探测条目"跳过必红"都在本场景一次跑齐，不需要重新编译；
//   · 准入钉死条目（哨兵注入必须保持准入形状）：
//       is_empty / finish_flag / debug_step_mode —— 克隆准入分别要求 true/false/false，
//       与副本构造默认值同值 → 跳过物化值上不可探测（正例相等断言仍覆盖它们）；
//       breakpoints —— 准入要求为空，无法注入非空哨兵（同上）；
//       soul_mark_effects / suit_effects / passive_effects / updater_effects ——
//       copy_bucket 对技能桶之外的条目一律拒绝（"Other buckets may be empty"），
//       无法注入内容做负例（结构比较覆盖"两侧皆空"）。
//     可探测负例覆盖其余 73 个表条目（含 ws 采样、trait_state_、五桶中的技能桶、
//     双管线探针、规则票、事件 watcher、tape 前缀）。
//   · 组件的深语义（ ContinuousEffect 节点所有权、parsed program 指针同一性、
//     tape 完整前缀、sink 重绑）由 scenario_battle_clone_effect_state /
//     scenario_battle_clone_db_effect / Room E2E 镜像 oracle 钉死，本场景只钉
//     "每个登记条目都被蓝图搬运"。
#include <fsm/battle_clone.h>
#include <fsm/battle_clone_fields.h>

#include <entities/pet_factory.h>
#include <entities/soul_mark_manager.h>
#include <entities/suit_manager.h>
#include <nlohmann/json.hpp>

#include <utils/flat_storage.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "scenario_harness.h"

namespace {
constexpr State kSettlement = State::BATTLE_ROUND_END;
constexpr int kSwordDance = 20010;  // DB 技能：效果 4 为 audited，可过克隆准入
constexpr int kBasicMove = 10001;   // 无副作用的 DB 技能

int g_probe_red = 0;   // 红伤管线探针计数（TEAM + Audited 条目随克隆复制）
int g_probe_pink = 0;  // 粉伤管线探针计数

void check_decision(const BattleContext& ctx) {
    CHECK(ctx.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT && ctx.need_input() &&
              !ctx.finish_flag && !ctx.debug_step_mode,
          "drift fixture must reach a fresh round decision");
}

ElfPet fixture_pet(int pet_id, const Skills& move, int speed, int hp) {
    const Skills blank(Skills::EmptyPetTag{});
    const std::array<Skills, 5> skills{move, blank, blank, blank, blank};
    numerical_properties stats{};
    stats[NumericalPropertyIndex::HP] = hp;
    stats[NumericalPropertyIndex::PHYSICAL_ATTACK] = 100;
    stats[NumericalPropertyIndex::SPECIAL_ATTACK] = 100;
    stats[NumericalPropertyIndex::DEFENSE] = 100;
    stats[NumericalPropertyIndex::SPECIAL_DEFENSE] = 100;
    stats[NumericalPropertyIndex::SPEED] = speed;
    return ElfPet(pet_id, "drift fixture", {0, 0}, Gender::NONE, {}, {}, stats, hp, 0,
                  false, skills);
}

std::array<SeerRobot, 2> drift_fixture() {
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({fixture_pet(1, Skills(kSwordDance), 200, 1200), empty, empty, empty, empty, empty}),
            SeerRobot({fixture_pet(4, Skills(kBasicMove), 100, 1200), empty, empty, empty, empty, empty})};
}

class DriftSource {
    // 本测试独占控制器与 FSM；无异步 I/O。
    struct Control final : scenario::StubControlBlock, BattleCloneControl {
        const BattleContext* context = nullptr;
        const BattleFsm* fsm = nullptr;
        bool clone_source_certified(const BattleContext& ctx,
                                    const BattleFsm& engine) const noexcept override {
            return context == &ctx && fsm == &engine && ctx.control_block_ == this;
        }
    } control_;
    BattleFsm fsm_{false};
    BattleContext ctx_;

public:
    explicit DriftSource(unsigned int seed) : ctx_(&control_, drift_fixture().data(), false, seed) {
        control_.context = &ctx_;
        control_.fsm = &fsm_;
        ctx_.enable_tape(true);
        fsm_.run(&ctx_);
        check_decision(ctx_);
    }

    BattleContext& context() { return ctx_; }

    std::unique_ptr<BattleCloneBranch> try_clone(std::string& error) {
        std::lock_guard<std::mutex> lock(ctx_.run_mutex);
        return BattleClone::owned_at_decision(ctx_, error);
    }
};

nlohmann::json drift_checkpoint(const BattleContext& ctx) {
    auto state = nlohmann::json::parse(ctx.getFullStateJson());
    state["testRng"] = ctx.rng().state();
    state["testCollected"] = ctx.operation_collected;
    state["testFinished"] = ctx.finish_flag;
    return state;
}

// ── 一次性哨兵（准入钉死的形状：注册一次，循环内不复注）─────────────────────
// 技能桶节点 = audited 效果 4；技能桶之外的四个时点桶准入要求为空（copy_bucket
// 只审计技能桶），因此它们只参与"两侧皆空"的结构比较。管线探针/规则票/watcher
// 均为 Audited 条目（准入要求），随蓝图复制到副本。
void setup_cloneable_sentinels(BattleContext& src) {
    auto& move = src.getPet(0).skills[0];
    const auto hit = move.effectBranches().find(SkillExecResult::HIT);
    CHECK(hit != move.effectBranches().end() && !hit->second.empty(),
          "drift fixture needs the audited effect 4 on HIT");
    Effect data = hit->second.front().effect;
    auto node = std::make_unique<ContinuousEffect>(std::move(data), kSettlement, 0, 1, src.roundCount);
    src.register_skill_effect(kSettlement, 0, std::move(node));

    src.register_damage_effect(DamagePhase::AMP, 0, DamageEffectCategory::AMP,
                               [](BattleContext*, int) { ++g_probe_red; },
                               EffectScope::TEAM, BattleCallbackCopy::Audited);
    src.register_pink_damage_effect(PinkDamagePhase::AMP, 0,
                                    [](BattleContext*, int) { ++g_probe_pink; },
                                    EffectScope::TEAM, BattleCallbackCopy::Audited);
    src.grant_penetration(0, /*level=*/2, /*ignore_attack_immunity=*/true,
                          /*ignore_damage_limit=*/true, /*counts=*/7, /*rounds=*/0,
                          RuleCategory::PENETRATE_ATTACK);
    src.event_center_.register_watcher(
        EventType::EVENT_SKILL_USED, 0, src.roundCount, 0, /*once=*/false,
        [](BattleContext*, const BattleEvent&) {}, WatcherScope::TEAM,
        src.watcher_valid_id[0], /*source_effect_id=*/0, BattleCallbackCopy::Audited);
    src.set_defeat_effects_suppressed(0, true);
}

// ── 组件写手（与 battle_clone.cpp 的专用写手一一对应的观测面）────────────────
bool bc_bucket_equal(const TimedBucket& a, const TimedBucket& b) {
    const auto& ma = a.all();
    const auto& mb = b.all();
    if (ma.size() != mb.size()) return false;
    for (const auto& [state, sides] : ma) {
        const auto it = mb.find(state);
        if (it == mb.end()) return false;
        for (int owner = 0; owner < 2; ++owner) {
            const auto& sa = sides[owner];
            const auto& sb = it->second[owner];
            if (sa.size() != sb.size()) return false;
            for (const auto& [key, effect] : sa) {
                (void)effect;
                if (!sb.count(key)) return false;
            }
        }
    }
    return a.active_round_count(0) == b.active_round_count(0) &&
           a.active_round_count(1) == b.active_round_count(1);
}

bool bc_watcher_equal(const EventWatcher& a, const EventWatcher& b) {
    return a.type == b.type && a.owner == b.owner && a.register_round == b.register_round &&
           a.duration_rounds == b.duration_rounds && a.once == b.once && a.scope_ == b.scope_ &&
           a.valid_id_ == b.valid_id_ && a.source_effect_id == b.source_effect_id &&
           a.clone_copyable == b.clone_copyable && (a.fn != nullptr) == (b.fn != nullptr);
}

// ws 整层没有逐成员 ==；采样覆盖操作选择/伤害/暴击/威力连击视图/检测位等区段，
// 整层一致性由 mirror oracle（getFullStateJson）兜底。
void bc_inject_ws_sample(BattleContext& ctx, unsigned nonce) {
    ctx.roundChoice[0][1] = static_cast<int>(nonce);  // roundChoice 即 ws.roundChoice 的引用别名
    ctx.ws.view_levels[1][3] = static_cast<int>(nonce);
    ctx.ws.damage_add_pct[0] = 1.5f;
    ctx.ws.resolvedDamage.base = static_cast<int>(nonce);
    ctx.ws.pendingDamage.attackerId = 1;
    ctx.ws.skill_exec_result[1] = SkillExecResult::HIT;
    ctx.ws.preemptive_right = PreemptiveRight::SEER_ROBOT_2;
    ctx.ws.cached_crit_damage[0] = static_cast<int>(nonce) + 1;
    ctx.ws.combo_view[0] = static_cast<int>(nonce);  // SkillView 写入 = 声明变威力
    ctx.ws.skill_power_view[1] = static_cast<int>(nonce);
    ctx.ws.guard_detect_damage[1] = static_cast<int>(nonce);
    ctx.ws.first_to_exhaust_foe = 1;
}

bool bc_ws_sample_equal(const BattleContext& a, const BattleContext& b) {
    return a.roundChoice[0][1] == b.roundChoice[0][1] &&
           a.ws.view_levels[1][3] == b.ws.view_levels[1][3] &&
           a.ws.damage_add_pct[0] == b.ws.damage_add_pct[0] &&
           a.ws.resolvedDamage.base == b.ws.resolvedDamage.base &&
           a.ws.pendingDamage.attackerId == b.ws.pendingDamage.attackerId &&
           a.ws.skill_exec_result[1] == b.ws.skill_exec_result[1] &&
           a.ws.preemptive_right == b.ws.preemptive_right &&
           a.ws.cached_crit_damage[0] == b.ws.cached_crit_damage[0] &&
           a.ws.combo_view[0].value == b.ws.combo_view[0].value &&
           a.ws.combo_view[0].rewritten == b.ws.combo_view[0].rewritten &&
           a.ws.skill_power_view[1].value == b.ws.skill_power_view[1].value &&
           a.ws.skill_power_view[1].rewritten == b.ws.skill_power_view[1].rewritten &&
           a.ws.guard_detect_damage[1] == b.ws.guard_detect_damage[1] &&
           a.ws.first_to_exhaust_foe == b.ws.first_to_exhaust_foe;
}

bool bc_trait_equal(const EffectiveTrait& a, const EffectiveTrait& b) {
    return a.kind == b.kind && a.idx == b.idx && a.star_level == b.star_level &&
           a.args[0] == b.args[0] && a.args[1] == b.args[1] &&
           a.proc_forced == b.proc_forced && a.proc_zeroed_le50 == b.proc_zeroed_le50 &&
           a.copied == b.copied && a.proc_override_permille == b.proc_override_permille &&
           a.any_attack_type == b.any_attack_type && a.modern_anomaly_channel == b.modern_anomaly_channel;
}
bool bc_trait_state_equal(const TraitState& a, const TraitState& b) {
    if (!bc_trait_equal(a.own, b.own)) return false;
    if (a.copies.size() != b.copies.size() || a.suppressions.size() != b.suppressions.size()) return false;
    for (std::size_t i = 0; i < a.copies.size(); ++i) {
        const auto& x = a.copies[i];
        const auto& y = b.copies[i];
        if (!bc_trait_equal(x.trait, y.trait) || x.source_owner != y.source_owner ||
            x.source_slot != y.source_slot || x.source_valid_id != y.source_valid_id) {
            return false;
        }
    }
    for (std::size_t i = 0; i < a.suppressions.size(); ++i) {
        const auto& x = a.suppressions[i];
        const auto& y = b.suppressions[i];
        if (x.kind != y.kind || x.source_owner != y.source_owner || x.source_slot != y.source_slot ||
            x.source_valid_id != y.source_valid_id) {
            return false;
        }
    }
    return true;
}

bool bc_any_equal(const StorageValue& a, const StorageValue& b) {
    if (a.type() != b.type()) return false;
    if (const int* p = storage_cast<int>(&a)) return *p == *storage_cast<int>(&b);
    if (const bool* p = storage_cast<bool>(&a)) return *p == *storage_cast<bool>(&b);
    if (const std::string* p = storage_cast<std::string>(&a)) return *p == *storage_cast<std::string>(&b);
    if (const std::pair<int, int>* p = storage_cast<std::pair<int, int>>(&a)) {
        return *p == *storage_cast<std::pair<int, int>>(&b);
    }
    if (const std::array<int, 12>* p = storage_cast<std::array<int, 12>>(&a)) {
        return *p == *storage_cast<std::array<int, 12>>(&b);
    }
    return false;  // check_storage 白名单之外的载荷不该出现在哨兵里
}

// ── 值字段哨兵机器（assign 语义，幂等可重入）────────────────────────────────
template <class...> struct BcAlwaysFalse : std::false_type {};
template <class T> struct BcIsStdArray : std::false_type {};
template <class E, std::size_t N> struct BcIsStdArray<std::array<E, N>> : std::true_type {};
template <class T> struct BcIsVector : std::false_type {};
template <class E, class A> struct BcIsVector<std::vector<E, A>> : std::true_type {};

// 结构体哨兵全部走**逐字段**注入/比较：这些聚合体（以及 EffectiveTrait/TraitOverlay）
// 带 padding，拷贝赋值不保证搬运 padding，memcmp 会随堆历史非确定性翻红。
bool bc_equal_value(const SkillReplaceSource& a, const SkillReplaceSource& b) {
    return a.active == b.active && a.source_owner == b.source_owner && a.slot == b.slot;
}
bool bc_equal_value(const BattleContext::LastLandedHit& a, const BattleContext::LastLandedHit& b) {
    return a.actor == b.actor && a.amount == b.amount && a.kind == b.kind && a.valid == b.valid;
}
bool bc_equal_value(const ExtraSpirit& a, const ExtraSpirit& b) {
    return a.element == b.element && a.state == b.state && a.source_effect_id == b.source_effect_id &&
           a.source_side == b.source_side && a.linked_slot == b.linked_slot;
}
bool bc_equal_value(const BattleContext::AttackDamageBoost& a, const BattleContext::AttackDamageBoost& b) {
    return a.source_effect_id == b.source_effect_id && a.remaining == b.remaining && a.pct == b.pct;
}
bool bc_equal_value(const BattleContext::HpConsumeMark& a, const BattleContext::HpConsumeMark& b) {
    return a.marker_side == b.marker_side && a.marker_slot == b.marker_slot &&
           a.target_side == b.target_side && a.target_slot == b.target_slot &&
           a.last_settled_round == b.last_settled_round;
}

template <class T> bool bc_equal_value(const T& a, const T& b) {
    if constexpr (std::is_array_v<T>) {
        for (std::size_t i = 0; i < std::extent_v<T>; ++i) {
            if (!bc_equal_value(a[i], b[i])) return false;
        }
        return true;
    } else if constexpr (BcIsStdArray<T>::value) {
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (!bc_equal_value(a[i], b[i])) return false;
        }
        return true;
    } else if constexpr (BcIsVector<T>::value) {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (!bc_equal_value(a[i], b[i])) return false;
        }
        return true;
    } else if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, std::map<int, int>> ||
                         std::is_same_v<T, std::unordered_set<int>>) {
        return a == b;
    } else if constexpr (std::is_same_v<T, FlatStorage>) {
        if (a.size() != b.size()) return false;
        for (const auto& [key, value] : a) {
            const auto it = b.find(key);
            if (it == b.end() || !bc_any_equal(value, it->second)) return false;
        }
        return true;
    } else if constexpr (std::is_integral_v<T> || std::is_enum_v<T> || std::is_floating_point_v<T>) {
        return a == b;
    } else {
        static_assert(BcAlwaysFalse<T>::value, "unsupported sentinel equality type");
    }
}

template <class T> void bc_inject_value(T& v, unsigned nonce) {
    if constexpr (std::is_array_v<T>) {
        for (std::size_t i = 0; i < std::extent_v<T>; ++i) {
            bc_inject_value(v[i], nonce + static_cast<unsigned>(i));
        }
    } else if constexpr (BcIsStdArray<T>::value) {
        for (std::size_t i = 0; i < v.size(); ++i) {
            bc_inject_value(v[i], nonce + static_cast<unsigned>(i));
        }
    } else if constexpr (BcIsVector<T>::value) {
        using E = typename T::value_type;
        v.clear();
        if constexpr (std::is_same_v<E, char>) {
            v.assign(9, static_cast<char>(0x30 + (nonce % 64)));
        } else if constexpr (std::is_same_v<E, int>) {
            v = {static_cast<int>(nonce), static_cast<int>(nonce) + 1};
        } else if constexpr (std::is_same_v<E, SkillReplaceSource>) {
            v.assign(2, SkillReplaceSource{true, 1, 3});
        } else if constexpr (std::is_same_v<E, BattleContext::LastLandedHit>) {
            v.assign(2, BattleContext::LastLandedHit{1, static_cast<int>(700001 + nonce), 1, true});
        } else if constexpr (std::is_same_v<E, ExtraSpirit>) {
            v.assign(2, ExtraSpirit{static_cast<int>(nonce), ExtraSpiritState::ALIVE,
                                    static_cast<int>(nonce) + 2, 1, 2});
        } else if constexpr (std::is_same_v<E, BattleContext::AttackDamageBoost>) {
            v.assign(2, BattleContext::AttackDamageBoost{static_cast<int>(nonce), 3, 25});
        } else if constexpr (std::is_same_v<E, BattleContext::HpConsumeMark>) {
            v.assign(2, BattleContext::HpConsumeMark{0, 1, 1, 2, static_cast<int>(nonce)});
        } else {
            static_assert(BcAlwaysFalse<E>::value, "unsupported vector sentinel element");
        }
    } else if constexpr (std::is_same_v<T, std::string>) {
        v = "drift-" + std::to_string(nonce);
    } else if constexpr (std::is_same_v<T, std::map<int, int>>) {
        v.clear();
        v.emplace(0, static_cast<int>(nonce));
        v.emplace(1, static_cast<int>(nonce) + 1);
    } else if constexpr (std::is_same_v<T, FlatStorage>) {
        // check_storage 白名单内的载荷类型（int/string/array<int,12>）。
        v.clear();
        std::array<int, 12> kit{};
        kit[0] = static_cast<int>(nonce);
        kit[11] = 12;
        v.emplace(static_cast<int>(nonce), static_cast<int>(nonce) + 1);
        v.emplace(static_cast<int>(nonce) + 1, std::string("drift"));
        v.emplace(static_cast<int>(nonce) + 2, kit);
    } else if constexpr (std::is_enum_v<T>) {
        v = static_cast<T>(nonce % 3);
    } else if constexpr (std::is_integral_v<T>) {
        v = static_cast<T>(700001 + nonce);
    } else if constexpr (std::is_same_v<T, SkillReplaceSource>) {
        v = SkillReplaceSource{true, 1, 3};
    } else if constexpr (std::is_same_v<T, BattleContext::LastLandedHit>) {
        v = BattleContext::LastLandedHit{1, static_cast<int>(700001 + nonce), 1, true};
    } else {
        static_assert(BcAlwaysFalse<T>::value, "unsupported sentinel injection type");
    }
}

// ── 单源表展开：条目标签 + 逐条目注入/相等函数 + 用例表 ─────────────────────
#define BC_TAG_(name, kind) struct BcTag_##name {};
BATTLE_CLONE_FIELDS(BC_TAG_)

// 准入钉死条目的注入覆盖（保持克隆准入形状；负例不可探测性见文件头口径）。
template <class Tag, class F> void bc_inject_field(Tag, F& field, unsigned nonce) {
    bc_inject_value(field, nonce);
}
inline void bc_inject_field(BcTag_is_empty, bool&, unsigned) {}
inline void bc_inject_field(BcTag_finish_flag, bool&, unsigned) {}
inline void bc_inject_field(BcTag_debug_step_mode, bool&, unsigned) {}
inline void bc_inject_field(BcTag_breakpoints, std::unordered_set<int>&, unsigned) {}
inline void bc_inject_field(BcTag_currentState, State&, unsigned) {}  // 决策点状态本身即哨兵
inline void bc_inject_field(BcTag_prev_round_preemptive_right, PreemptiveRight& field, unsigned nonce) {
    // 三值枚举走通用 nonce%3 会在部分序号上落回默认 SEER_ROBOT_1，负例就"跳过也相等"
    // 漏检——显式钉成两个非默认值轮换。
    field = (nonce % 2 == 0) ? PreemptiveRight::SEER_ROBOT_2 : PreemptiveRight::NONE;
}
inline void bc_inject_field(BcTag_pet_defeat_reactions, DefeatReactionPolicy (&field)[2][6], unsigned nonce) {
    // 二值枚举：通用 nonce%3 会注入越界值 2，这里显式在合法域内轮换。
    for (int s = 0; s < 2; ++s)
        for (int k = 0; k < 6; ++k)
            field[s][k] = ((nonce + s + k) % 2) ? DefeatReactionPolicy::CleanupOnly : DefeatReactionPolicy::Normal;
}
inline void bc_inject_field(BcTag_operation_collected, std::array<bool, 2>& field, unsigned nonce) {
    field = (nonce % 2 == 0) ? std::array<bool, 2>{true, false} : std::array<bool, 2>{false, true};
}
inline void bc_inject_field(BcTag_first_submitted_side, std::int8_t& field, unsigned nonce) {
    // 与 operation_collected 同向：已收的那一侧就是本窗口先交成的一方（-1 = 无人交成）。
    field = static_cast<std::int8_t>(nonce % 2);
}
inline void bc_inject_field(BcTag_on_stage, int (&field)[2], unsigned nonce) {
    field[0] = 1 + static_cast<int>(nonce % 4);  // ∈ [1,4] ⊂ [0,6)：准入只查范围
    field[1] = 2 + static_cast<int>(nonce % 3);
}

#define BC_DECL_(name, kind) \
    void bc_inject_##name(BattleContext&, unsigned); \
    bool bc_equal_##name(const BattleContext&, BattleContext&);
BATTLE_CLONE_FIELDS(BC_DECL_)

#define BC_GEN_INJECT_(name, kind)     BC_GEN_INJECT_##kind(name)
#define BC_GEN_INJECT_Scalar(name) \
    void bc_inject_##name(BattleContext& src, unsigned nonce) { bc_inject_field(BcTag_##name{}, src.name, nonce); }
#define BC_GEN_INJECT_CArray(name)     BC_GEN_INJECT_Scalar(name)
#define BC_GEN_INJECT_StdArray(name)   BC_GEN_INJECT_Scalar(name)
#define BC_GEN_INJECT_Vector(name)     BC_GEN_INJECT_Scalar(name)
#define BC_GEN_INJECT_String(name)     BC_GEN_INJECT_Scalar(name)
#define BC_GEN_INJECT_MapAny(name)     BC_GEN_INJECT_Scalar(name)
#define BC_GEN_INJECT_Component(name)  /* 组件写手手写在下方 */
BATTLE_CLONE_FIELDS(BC_GEN_INJECT_)
#undef BC_GEN_INJECT_

#define BC_GEN_EQUAL_(name, kind)      BC_GEN_EQUAL_##kind(name)
#define BC_GEN_EQUAL_Scalar(name) \
    bool bc_equal_##name(const BattleContext& a, BattleContext& b) { return bc_equal_value(a.name, b.name); }
#define BC_GEN_EQUAL_CArray(name)      BC_GEN_EQUAL_Scalar(name)
#define BC_GEN_EQUAL_StdArray(name)    BC_GEN_EQUAL_Scalar(name)
#define BC_GEN_EQUAL_Vector(name)      BC_GEN_EQUAL_Scalar(name)
#define BC_GEN_EQUAL_String(name)      BC_GEN_EQUAL_Scalar(name)
#define BC_GEN_EQUAL_MapAny(name)      BC_GEN_EQUAL_Scalar(name)
#define BC_GEN_EQUAL_Component(name)   /* 组件写手手写在下方 */
BATTLE_CLONE_FIELDS(BC_GEN_EQUAL_)
#undef BC_GEN_EQUAL_
#undef BC_GEN_INJECT_

// 组件观测写手（与 battle_clone.cpp 的专用写手一一对应）。
void bc_inject_skills_effects(BattleContext&, unsigned) {}
bool bc_equal_skills_effects(const BattleContext& a, BattleContext& b) {
    return bc_bucket_equal(a.skills_effects, b.skills_effects);
}
void bc_inject_soul_mark_effects(BattleContext&, unsigned) {}
bool bc_equal_soul_mark_effects(const BattleContext& a, BattleContext& b) {
    return bc_bucket_equal(a.soul_mark_effects, b.soul_mark_effects);
}
void bc_inject_suit_effects(BattleContext&, unsigned) {}
bool bc_equal_suit_effects(const BattleContext& a, BattleContext& b) {
    return bc_bucket_equal(a.suit_effects, b.suit_effects);
}
void bc_inject_passive_effects(BattleContext&, unsigned) {}
bool bc_equal_passive_effects(const BattleContext& a, BattleContext& b) {
    return bc_bucket_equal(a.passive_effects, b.passive_effects);
}
void bc_inject_death_cleanup_effects(BattleContext&, unsigned) {}
bool bc_equal_death_cleanup_effects(const BattleContext& a, BattleContext& b) {
    return bc_bucket_equal(a.death_cleanup_effects, b.death_cleanup_effects);
}
void bc_inject_updater_effects(BattleContext&, unsigned) {}
bool bc_equal_updater_effects(const BattleContext& a, BattleContext& b) {
    return bc_bucket_equal(a.updater_effects, b.updater_effects);
}
void bc_inject_damage_pipeline_(BattleContext&, unsigned) {}
bool bc_equal_damage_pipeline_(const BattleContext& a, BattleContext& b) {
    (void)a;
    g_probe_red = 0;
    b.damage_pipeline_.run(&b, 0, 1, DamagePipeline::phase_bit(DamagePhase::AMP));
    return g_probe_red != 0;  // 蓝图搬运了探针条目 → 副本管线里跑得到
}
void bc_inject_pink_damage_pipeline_(BattleContext&, unsigned) {}
bool bc_equal_pink_damage_pipeline_(const BattleContext& a, BattleContext& b) {
    (void)a;
    g_probe_pink = 0;
    b.pink_damage_pipeline_.run(&b, 0, 1);
    return g_probe_pink != 0;
}
void bc_inject_rule_center_(BattleContext&, unsigned) {}
bool bc_equal_rule_center_(const BattleContext& a, BattleContext& b) {
    const auto qa = a.rule_center_.query_penetrate(0, RuleCategory::PENETRATE_ATTACK, a.roundCount);
    const auto qb = b.rule_center_.query_penetrate(0, RuleCategory::PENETRATE_ATTACK, b.roundCount);
    return qa.valid == qb.valid && qa.level == qb.level &&
           qa.ignore_attack_immunity == qb.ignore_attack_immunity &&
           qa.ignore_damage_limit == qb.ignore_damage_limit;
}
void bc_inject_tape_(BattleContext&, unsigned) {}
bool bc_equal_tape_(const BattleContext& a, BattleContext& b) {
    return a.tape_.enabled() == b.tape_.enabled() && a.tape_.next_seq() == b.tape_.next_seq() &&
           a.tape_.samples().size() == b.tape_.samples().size();
}
void bc_inject_event_center_(BattleContext&, unsigned) {}
bool bc_equal_event_center_(const BattleContext& a, BattleContext& b) {
    const auto& wa = a.event_center_.watchers();
    const auto& wb = b.event_center_.watchers();
    if (wa.size() != wb.size()) return false;
    for (const auto& [id, watcher] : wa) {
        const auto it = wb.find(id);
        if (it == wb.end() || !bc_watcher_equal(watcher, it->second)) return false;
    }
    return a.is_defeat_effects_suppressed(0) == b.is_defeat_effects_suppressed(0) &&
           a.is_defeat_effects_suppressed(1) == b.is_defeat_effects_suppressed(1);
}
void bc_inject_ws(BattleContext& src, unsigned nonce) { bc_inject_ws_sample(src, nonce); }
bool bc_equal_ws(const BattleContext& a, BattleContext& b) { return bc_ws_sample_equal(a, b); }
void bc_inject_trait_state_(BattleContext& src, unsigned nonce) {
    src.trait_state_[0].suppressions.clear();
    src.trait_state_[1].copies.clear();
    src.suppress_common_trait(0, TraitKind::InstantKill, 1, src.round_effect_valid_id[1], -1);
    EffectiveTrait trait;
    trait.kind = TraitKind::Hardness;
    trait.idx = 2;
    trait.star_level = 1;
    trait.args[0] = static_cast<int>(nonce % 60) + 1;
    trait.args[1] = 0;
    src.copy_common_trait(1, trait, 0, src.round_effect_valid_id[0], -1);
}
bool bc_equal_trait_state_(const BattleContext& a, BattleContext& b) {
    return bc_trait_state_equal(a.trait_state_[0], b.trait_state_[0]) &&
           bc_trait_state_equal(a.trait_state_[1], b.trait_state_[1]);
}
void bc_inject_anomaly_view_layers(BattleContext& src, unsigned nonce) {
    src.anomaly_view_layers.clear();
    src.anomaly_view_layers.push_back({static_cast<int>(nonce), 1, 3});
}
bool bc_equal_anomaly_view_layers(const BattleContext& a, BattleContext& b) {
    const auto& va = a.anomaly_view_layers;
    const auto& vb = b.anomaly_view_layers;
    if (va.size() != vb.size()) return false;
    for (std::size_t i = 0; i < va.size(); ++i) {
        if (va[i].effect_id != vb[i].effect_id || va[i].side != vb[i].side ||
            va[i].layers != vb[i].layers) {
            return false;
        }
    }
    return true;
}
void bc_inject_effect_arg_faults(BattleContext& src, unsigned nonce) {
    src.effect_arg_faults.clear();
    BattleContext::EffectArgFault fault;
    fault.effect_id = static_cast<int>(nonce);
    fault.state = static_cast<int>(kSettlement);
    fault.round = 2;
    fault.int_args = {1, 2, 3};
    fault.note = "drift-sentinel";
    src.effect_arg_faults.push_back(std::move(fault));
}
bool bc_equal_effect_arg_faults(const BattleContext& a, BattleContext& b) {
    const auto& va = a.effect_arg_faults;
    const auto& vb = b.effect_arg_faults;
    if (va.size() != vb.size()) return false;
    for (std::size_t i = 0; i < va.size(); ++i) {
        if (va[i].effect_id != vb[i].effect_id || va[i].state != vb[i].state ||
            va[i].round != vb[i].round || va[i].int_args != vb[i].int_args ||
            va[i].note != vb[i].note) {
            return false;
        }
    }
    return true;
}

// 哨兵注入无法区分"跳过物化"与"本来就同值"的条目（见文件头口径），负例跳过它们。
constexpr bool bc_sentinel_pinned(std::string_view name) {
    return name == "is_empty" || name == "finish_flag" || name == "debug_step_mode" ||
           name == "breakpoints" || name == "soul_mark_effects" || name == "suit_effects" ||
           name == "passive_effects" || name == "death_cleanup_effects" ||
           name == "updater_effects";
}

struct BcCase {
    const char* name;
    BattleCloneFieldKind kind;
    void (*inject)(BattleContext&, unsigned);
    bool (*equal)(const BattleContext&, BattleContext&);
    bool mut_detectable;
};

#define BC_ROW_(name, kind) \
    {#name, BattleCloneFieldKind::kind, &bc_inject_##name, &bc_equal_##name, !bc_sentinel_pinned(#name)},
constexpr BcCase kCases[] = {BATTLE_CLONE_FIELDS(BC_ROW_)};
#undef BC_ROW_
static_assert(std::size(kCases) == kBattleCloneFieldCount, "用例表必须与单源字段表同长同序");

void inject_all(BattleContext& src, unsigned nonce) {
    for (const BcCase& c : kCases) {
        c.inject(src, nonce);
    }
}

void run_blueprint_drift() {
    DriftSource source(1234u);
    BattleContext& src = source.context();
    setup_cloneable_sentinels(src);
    inject_all(src, 1u);

    // ── 正例：全量哨兵 → 克隆 → 逐字段相等 ──────────────────────────────────
    std::string error;
    const auto before = drift_checkpoint(src);
    auto positive = source.try_clone(error);
    CHECK(positive != nullptr, "positive clone must pass admission: " << error);
    {
        BattleContext& dst = positive->context();
        for (const BcCase& c : kCases) {
            CHECK(c.equal(src, dst), "positive: blueprint field " << c.name << " must match the source bit-for-bit");
        }
    }
    CHECK(drift_checkpoint(src) == before, "positive clone must not touch the source");

    // ── 负例（MUT 分段开关）：逐条目跳过物化，逐字段断言必须红 ───────────────
    int mutated = 0;
    for (std::size_t i = 0; i < std::size(kCases); ++i) {
        const BcCase& c = kCases[i];
        if (!c.mut_detectable) continue;
        ++mutated;
        inject_all(src, static_cast<unsigned>(i) + 7u);
        const auto snapshot = drift_checkpoint(src);
        battle_clone_test_set_materialize_skip(static_cast<int>(i));
        auto branch = source.try_clone(error);
        battle_clone_test_set_materialize_skip(-1);
        CHECK(branch != nullptr, "MUT skip of " << c.name << " must still clone: " << error);
        BattleContext& dst = branch->context();
        if (static_cast<int>(BattleCloneFieldOrdinal::on_stage) == static_cast<int>(i)) {
            // 跳过 on_stage 物化时副本登场槽保持未初始化——钉回可索引状态，
            // 管线探针类断言（getPet 索引）才安全。on_stage 自身的负例断言仍成立：
            // 哨兵值 ∈ [1,4]x[2,4] ≠ {0,0}。
            dst.on_stage[0] = 0;
            dst.on_stage[1] = 0;
        }
        CHECK(!c.equal(src, dst),
              "MUT: skipping the materialize write of " << c.name << " must be caught by the field assert");
        for (std::size_t j = 0; j < std::size(kCases); ++j) {
            if (j == i) continue;
            CHECK(kCases[j].equal(src, dst),
                  "MUT skip of " << c.name << " must not disturb " << kCases[j].name);
        }
        CHECK(drift_checkpoint(src) == snapshot, "MUT clone must not touch the source");
    }
    CHECK(mutated >= 70, "the MUT sweep must cover most table entries (ran " << mutated << "/"
                             << std::size(kCases) << ")");
}
}  // namespace

int main(int argc, char** argv) {
    // 与 clone 场景同款：先装载本构建的三类插件与官方 DB，再装配对局。
    namespace fs = std::filesystem;
    const auto plugins = argc > 1 ? fs::absolute(argv[1])
                                  : fs::absolute(argv[0]).parent_path() / "plugins";
    CHECK(fs::is_directory(plugins / "moves_lib") && fs::is_directory(plugins / "soul_lib") &&
              fs::is_directory(plugins / "suit_lib"),
          "expected same-build plugin directories under " << plugins);
    auto& moves = EffectFactory::getInstance((plugins / "moves_lib").string());
    auto& souls = SoulMarkManager::getInstance((plugins / "soul_lib").string());
    auto& suits = SuitManager::getInstance((plugins / "suit_lib").string());
    CHECK(!moves.registered_effect_ids().empty() && !souls.registered_soulmark_ids().empty() &&
              !suits.registered_suit_ids().empty(),
          "same-build moves, soul and suit plugins must load");
    const auto db = argc > 2 ? argv[2] : official_data::kDefaultOfficialDatabasePath;
    CHECK(PetFactory::initialize_runtime_data(db), "official DB initialization failed: " << db);

    run_blueprint_drift();
}
