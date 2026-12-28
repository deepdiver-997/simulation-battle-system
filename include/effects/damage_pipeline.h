#ifndef DAMAGE_PIPELINE_H
#define DAMAGE_PIPELINE_H

#include <effects/battle_callback_copy.h>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <algorithm>
#include <array>
#include <functional>
#include <type_traits>
#include <cassert>
#include <vector>

class BattleContext;

/**
 * DamagePhase - 伤害修正节点（有序）
 *
 * 伤害值在 workspace（resolvedDamage.final）中流经各节点，每个节点的效果读取/修改它。
 * 节点顺序决定机制胜负——**顺序即机制**：
 *   - "693 增伤乱穿犀牛" = 那个增伤挂在犀牛检测（GUARD_DETECT）**之后**的节点；
 *   - "保底伤害不触发犀牛超350回满" = 同上，保底也在犀牛检测之后把伤害抬起来；
 *   - "锁伤最后再拦一次" = 锁伤挂在保底之后的 CAP；
 *   - "无法被击穿的锁伤" = 那个锁伤挂在 FINAL_CORRECT（最终修正）。
 *
 * 顺序来自两条官方口径的合并（用户 2026-09-14 逐条确认）：
 *   · 时点链（L345）：「犀牛魂印—通用增伤—693增伤—保底伤害—护盾（从先到后）」
 *   · 减伤区固定顺序（L402）：「分出增伤区、减伤区，不再进行相互穿插。减伤顺序将固定为：
 *     点数减伤——百分比减伤——伤害锁定——伤害免疫」
 *   辅以 L254「坚硬是靠前的减伤，乘法计算，**时点早于保底伤害**」→ 保底在减伤之后。
 *
 * 2026-09-15 新增通用特性阶段（new_se stat=1，见 effects/trait_state.h）：
 *   · `REDUCE_TRAIT`（AMP_EXTRA 与 REDUCE_FLAT 之间）：坚硬——非通用减伤区、乘法、早于保底
 *     （L254）；只免红伤。
 *   · （瞬杀不在管线里：0-5 星统一为"红伤落地后 force_hp_to_zero 归零秒杀"，
 *     钩位在 finish_attack_damage；曾短暂存在的 TRAIT_REPLACE 红伤拉高阶段已随
 *     游戏口径更新移除——2026-09-16，需要"特性早期改伤害"时再加回。）
 *
 * ⚠️ `kOrder` 是**一个可改常量**：实测口径若有出入，改一行顺序即可，不用动任何回调。
 *
 * ⚠️ **两处已记档的待做**（阶段在、生产者未做，别当成 bug）：
 *   · `FLOOR` / `CAP` 目前**零注册**（保底/锁伤的具体效果还没实现）。实现**锁伤时必须查
 *     `ws.attack_credential[attacker].ignore_damage_limit`（官方 697「无视伤害限制」）**——
 *     该凭证现在写入完备却零消费，是死凭证。
 *   · 护盾/护罩仍留在 `deal_damage`（**管线之后**）。官方 L269 是"体验服规划"、L347 的算例
 *     又暗示护盾可能在 693 增伤之前，两处不一致 → 待实测后再决定是否挪进管线。
 */
enum class DamagePhase {
    GUARD_DETECT,  // 犀牛魂印：受高伤检测/挡伤/回满——**看到的必须是未增伤的值**（时点链第一位）
    AMP,           // 通用增伤（加法）——"造成攻击伤害提升X%"一族
    AMP_EXTRA,     // 非通用增伤（乘法）——"**额外**提升X%"一族（693；精神（特攻门控）也在此阶段）
    REDUCE_TRAIT,  // 通用特性·坚硬：靠前的**乘法**减伤——非通用减伤区、早于保底（L254）、只免红伤
    REDUCE_FLAT,   // 点数减伤——"减伤N点"
    REDUCE_PCT,    // 百分比减伤——加算槽求和(钳 ±100) + 乘算槽连乘
    FLOOR,         // 保底伤害（最低伤害）——减伤之后、锁伤之前
    CAP,           // 伤害锁定（最高伤害）——最后再拦一次；**697 凭证可穿**
    BLOCK,         // 挡伤/免伤归零（防御：次数免伤、"免疫下1次攻击伤害"、概率挡伤）
    DETECT,        // 受击检测/触发（反伤、附伤）
    FINAL_CORRECT, // 最终修正（归零/不可击穿的锁伤）
};

/**
 * DamageEffectCategory - 伤害效果类别（用于按类别抑制）
 *
 * ⚠️ 减伤(MITIGATE) 与 挡伤(BLOCK) **必须分开**：官方口径下"使对手挡伤失效"
 *    （怒涛·沧岚 蚀砚之泪≥4滴）只废掉**归零类**（免伤/挡伤/弹伤/受高伤转化），
 *    **减伤不被无视**（"减伤100%、点数减伤全都是不能被无视的效果"）。
 *
 * 蚀砚之泪≥4滴 = 置对手 `damage_suppress_mask |= BLOCK|DETECT`，
 * 该对手所有 BLOCK/DETECT 类别的伤害效果在 walk 时被跳过。
 * 增伤（AMP）与减伤（MITIGATE）不受影响。新效果声明类别即可被同类抑制自动覆盖，
 * 无两两硬编码。
 */
enum class DamageEffectCategory {
    AMP,      // 增伤（进攻）
    MITIGATE, // 减伤/保底/锁伤（防御，数值削减）—— **不可被"挡伤失效"无视**
    BLOCK,    // 挡伤/免伤归零（防御：完全挡下本次伤害）—— 可被"挡伤失效"无视
    DETECT,   // 检测/触发（防御：受高伤回血、反伤、转化体力）—— 可被"挡伤失效"无视
};

// ── P2 克隆优化：管线条目描述符（trivially copyable）────────────────────────
//
// 条目 = {运行入口 invoke, POD 载荷 payload, 元数据标志}，整桶扁平 vector——
// clone_into 退化为"准入走查 + 一次 vector 拷贝（分配 + memmove）"，原 14.8µs 的
// std::function 逐条拷贝（SBO 密度差 + 不可平凡拷贝 + 分桶各自分配）归零。
//
// 三种回调形态（对外注册接口语义不变，见 register_effect 模板 + 描述符 overload）：
//   ① 无捕获回调（默认引擎回调/绝大多数探针）：注册时取裸函数指针进 payload 首槽，
//      invoke = 共享的 damage_direct_invoke——原 std::function 形态的等价物。
//      ⚠️ 捕获检测必须在**裸可调用体**上做（is_convertible 到函数指针）：无捕获
//      lambda 一旦装箱成 std::function，target<函数指针>() 恒空（闭包类型≠函数
//      指针类型）——所以管线收模板 Fn，battleContext.h 包装层不预装箱。
//   ② 描述符直注（捕获迁移进 payload 的调用点，如 curse 保底/窗口减伤/减粉）：
//      invoke = 调用点静态函数，payload = 捕获状态的 POD 快照；可变状态（次数窗）
//      就地改 payload——克隆按值携带当前状态，与原闭包拷贝语义逐位一致；
//   ③ 捕获闭包后备：带捕获的 std::function 走堆盒（唯一所有权）。Audited 盒条目
//      仍可克隆（clone_into 逐条深拷 std::function——原语义：审计位为闭包克隆
//      安全性背书）；Unverified 盒条目照旧使 clone_into 整体拒绝。
//
// ⚠️ payload 容量 32B：实测全部描述符注册 ≤ 3 int / 1 fn 指针（curse/窗口/减粉族），
//    超容量在 store() 编译期 static_assert 红——拒绝静默截断。
struct DamagePayload {
    static constexpr std::size_t kCapacity = 32;
    unsigned char bytes[kCapacity] = {};

    template <class T>
    void store(const T& value) {
        static_assert(sizeof(T) <= kCapacity, "damage payload overflow: shrink the capture set");
        std::memcpy(bytes, &value, sizeof(T));
    }
    template <class T>
    T load() const {
        static_assert(sizeof(T) <= kCapacity, "damage payload overflow: shrink the capture set");
        T value;
        std::memcpy(&value, bytes, sizeof(T));
        return value;
    }
};

// 共享派发器（形态①）：payload 首槽 = 裸回调指针。
inline void damage_direct_invoke(BattleContext* ctx, int owner, DamagePayload& payload) {
    const auto fn = payload.load<void (*)(BattleContext*, int)>();
    if (fn) {
        fn(ctx, owner);
    }
}

struct DamageEffect {
    using Invoke = void (*)(BattleContext*, int owner, DamagePayload& payload);
    Invoke invoke = nullptr;                       // 运行入口（closure 非空时为空）
    DamagePayload payload{};                       // POD 参数载荷
    std::function<void(BattleContext*, int)>* closure = nullptr;  // 捕获闭包后备（唯一所有权）
    DamageEffectCategory category = DamageEffectCategory::AMP;
    int valid_id = 0;
    unsigned char phase = 0;                       // 所属阶段（扁平序重建用）
    unsigned char owner = 0;                       // 所属方（同上）
    bool team = false;
    bool clone_copyable = false;
};

/**
 * DamagePipeline - 伤害修正管线
 *
 * 每阶段每方一个效果段；walk 按阶段序执行，读/写 ctx->resolvedDamage（伤害值）。
 * 执行前检查所属方的 damage_suppress_mask，被抑制的类别直接跳过。
 * 萨瑞卡式"受高伤检测+归零/回满" = 在 **GUARD_DETECT** 阶段读 resolvedDamage.final，> 阈值则处理
 * ——放链首是为了让"之后才发生的增伤/保底"穿过它（官方"693 增伤乱穿犀牛"的成因）。
 *
 * ⚠️ 打盔（技能无效）时**管线整段不跑**（`handle_*_AttackDamage` 早退）→ 次数型减伤/免伤
 *    天然**不被消耗**，与官方"打盔不会消耗点数减伤，既然不消耗那自然也不会触发"一致。
 *
 * P2 存储：条目扁平向量（(phase, owner) 升序段、段内保持注册序）+ 段游标表——
 * run 的迭代仍是连续切片（与分桶向量同形状），克隆是单次分配 + memmove。
 */
class DamagePipeline {
public:
    static constexpr int kPhaseCount = 11;

    DamagePipeline() = default;
    DamagePipeline(const DamagePipeline&) = delete;
    DamagePipeline& operator=(const DamagePipeline&) = delete;
    ~DamagePipeline() { release_closures(); }

    // 形态①/③：裸可调用体注册（对外语义不变）。无捕获（可转换函数指针）→ 描述符；
    // 带捕获 → 堆盒后备；盒内若装的是显式函数指针照样取直（target<> 探测）。
    template <class Fn>
    void register_effect(DamagePhase phase, int owner, DamageEffectCategory category,
                         Fn&& fn,
                         int valid_id = 0, bool team = false,
                         BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        if (owner < 0 || owner > 1) {
            return;
        }
        compact(static_cast<int>(phase), owner, valid_id);
        if constexpr (std::is_convertible_v<Fn, void (*)(BattleContext*, int)>) {
            void (*const direct)(BattleContext*, int) = fn;
            DamagePayload payload;
            payload.store(direct);
            insert(static_cast<int>(phase), owner,
                   DamageEffect{&damage_direct_invoke, payload, nullptr, category, valid_id,
                                0, 0, team, copy == BattleCallbackCopy::Audited});
        } else {
            auto box = std::function<void(BattleContext*, int)>(std::forward<Fn>(fn));
            if (const auto* direct = box.target<void (*)(BattleContext*, int)>()) {
                DamagePayload payload;
                payload.store(*direct);
                insert(static_cast<int>(phase), owner,
                       DamageEffect{&damage_direct_invoke, payload, nullptr, category, valid_id,
                                    0, 0, team, copy == BattleCallbackCopy::Audited});
                return;
            }
            insert(static_cast<int>(phase), owner,
                   DamageEffect{nullptr, {}, new std::function<void(BattleContext*, int)>(std::move(box)),
                                category, valid_id, 0, 0, team,
                                copy == BattleCallbackCopy::Audited});
        }
    }

    // 形态②：描述符直注（捕获迁移进 payload 的调用点）。invoke 不得为空。
    void register_effect(DamagePhase phase, int owner, DamageEffectCategory category,
                         void (*invoke)(BattleContext*, int, DamagePayload&),
                         const DamagePayload& payload,
                         int valid_id = 0, bool team = false,
                         BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        if (owner < 0 || owner > 1 || !invoke) {
            return;
        }
        compact(static_cast<int>(phase), owner, valid_id);
        insert(static_cast<int>(phase), owner,
               DamageEffect{invoke, payload, nullptr, category, valid_id,
                            0, 0, team, copy == BattleCallbackCopy::Audited});
    }

    // 克隆（BattleClone::owned_from_pause 的 build 段调用）：全条目审计位可克隆才放行。
    // 描述符条目 trivially copyable → 拷贝 = 一次分配 + memmove；捕获闭包盒条目逐条
    // 深拷 std::function（原语义：审计位为闭包克隆安全性背书；克克隆条目通常为 0）。
    bool clone_into(DamagePipeline& destination) const {
        for (const DamageEffect& effect : entries_) {
            if (!effect.clone_copyable) return false;
        }
        auto copy = entries_;
        for (DamageEffect& effect : copy) {
            if (effect.closure) {
                effect.closure = new std::function<void(BattleContext*, int)>(*effect.closure);
            }
        }
        destination.release_closures();
        destination.entries_.swap(copy);
        destination.ranges_ = ranges_;
        return true;
    }

    // 克隆蓝图物化专用（BattleClone::owned_from_pause 的 build→materialize 两段式）：
    // 把本管线的条目整体**移交**给 destination（move 语义，不重拷、不重校验——
    // build 阶段的 clone_into 已完成 clone_copyable 准入校验）。移交后本管线回到空态。
    // 成员布局不变（插件 ABI 不受影响：纯新增 inline 方法，无新数据成员）。
    void hand_off(DamagePipeline& destination) {
        destination.entries_ = std::move(entries_);
        destination.ranges_ = ranges_;
        entries_.clear();
        ranges_ = {};
    }

    /**
     * walk - 按阶段序执行双方伤害效果。
     * 各阶段内先执行攻击方，再执行防御方（顺序可随游戏知识调整）。
     * 效果通过 ctx->resolvedDamage 读取/修改当前伤害值。
     *
     * `phase_mask`（bit = (int)DamagePhase）：**只跑掩码里的阶段**，默认全跑。
     *   用途：**属性伤害**只吃一部分阶段（锁伤 / 挡伤阶段），不吃攻击伤害的增·减伤
     *   —— 见 `deal_attribute_damage` 与 `DamageSnapshot::skip_routine_block`。
     */
    void run(BattleContext* ctx, int attacker, int defender,
             uint32_t phase_mask = kAllPhases);

    // 全阶段（默认）。
    static constexpr uint32_t kAllPhases = 0xFFFFFFFFu;
    // 单个阶段的掩码位。
    static constexpr uint32_t phase_bit(DamagePhase phase) {
        return 1u << static_cast<int>(phase);
    }

    void clear() {
        release_closures();
        entries_.clear();
        ranges_ = {};
    }

    // ⚠️ **顺序即机制**：改这里就是改机制（见 DamagePhase 的长注释）。改一行即可，不用动回调。
    static constexpr DamagePhase kOrder[kPhaseCount] = {
        DamagePhase::GUARD_DETECT,   // 犀牛魂印（看未增伤的值）
        DamagePhase::AMP,            // 通用增伤（加法）
        DamagePhase::AMP_EXTRA,      // 非通用增伤（乘法）——693；精神（特攻门控）也在此阶段
        DamagePhase::REDUCE_TRAIT,   // 通用特性·坚硬（乘法减伤，早于减伤区/保底）
        DamagePhase::REDUCE_FLAT,    // 点数减伤
        DamagePhase::REDUCE_PCT,     // 百分比减伤
        DamagePhase::FLOOR,          // 保底伤害
        DamagePhase::CAP,            // 伤害锁定（末位再拦一次，697 凭证可穿）
        DamagePhase::BLOCK,          // 伤害免疫/挡伤归零
        DamagePhase::DETECT,         // 受击检测/触发（反伤、附伤）
        DamagePhase::FINAL_CORRECT,  // 最终修正（不可击穿）
    };

private:
    // (phase, owner) 段游标；段内 = [begin, end)，保持注册序。
    struct Range {
        uint32_t begin = 0;
        uint32_t end = 0;
    };

    // ── ABI 尺寸锚（零布局变化，零 ABI bump）─────────────────────────────
    // 本类被 BattleContext 按值嵌入。P2 把 [phase][owner] 分桶向量改为扁平描述符
    // 向量 + 段游标表，**尺寸/对齐必须与 P2 前（22 个 std::vector 的分桶结构）逐位
    // 一致**，差额用 pad 字节补齐：BattleContext 字段偏移不漂移、sizeof 不变。
    // 构建期静态锚钉死，防 pad 漏算（平台向量头尺寸变化时编译即红）。
    struct AbiAnchor {
        std::array<std::array<std::vector<DamageEffect>, 2>, kPhaseCount> legacy;
    };
    static constexpr std::size_t kFlatBytes =
        sizeof(std::vector<DamageEffect>) + sizeof(std::array<Range, 2>) * kPhaseCount;
    static_assert(kFlatBytes <= sizeof(AbiAnchor),
                  "flat pipeline storage must not outgrow the legacy bucket layout");

    std::vector<DamageEffect> entries_;   // (phase, owner) 升序段；段内保持注册序
    std::array<std::array<Range, 2>, kPhaseCount> ranges_{};
    unsigned char abi_pad_[sizeof(AbiAnchor) - kFlatBytes] = {};   // ABI 锚补齐（勿用）

    // 段游标表重建：单遍前缀累计（条目必须保持 (phase, owner) 升序）。
    void rebuild_ranges() {
        uint32_t cursor = 0;
        for (auto& phase : ranges_) {
            for (auto& r : phase) {
                r.begin = cursor;
                r.end = cursor;
            }
        }
        for (const DamageEffect& e : entries_) {
            ++ranges_[e.phase][e.owner].end;
            ++cursor;
        }
        uint32_t begin = 0;
        for (auto& phase : ranges_) {
            for (auto& r : phase) {
                r.begin = begin;
                r.end = begin + r.end;   // end：段计数 → 绝对位（begin/end 均为绝对下标）
                begin = r.end;
            }
        }
    }

    // 在 (phase, owner) 段尾插入（保序），随后重建游标表。
    void insert(int phase_idx, int owner, DamageEffect&& entry) {
        entry.phase = static_cast<unsigned char>(phase_idx);
        entry.owner = static_cast<unsigned char>(owner);
        const uint32_t at = ranges_[phase_idx][owner].end;
        entries_.insert(entries_.begin() + at, std::move(entry));
        rebuild_ranges();
#ifndef NDEBUG
        // Debug 不变量：段序保持 + 游标表与条目数一致（run 切片与克隆准入都依赖）。
        assert(std::is_sorted(entries_.begin(), entries_.end(),
                              [](const DamageEffect& a, const DamageEffect& b) {
                                  return a.phase < b.phase
                                      || (a.phase == b.phase && a.owner < b.owner);
                              }) && "pipeline entries must stay (phase,owner)-sorted");
        {
            uint32_t total = 0;
            for (auto& ph : ranges_) for (auto& r : ph) total += r.end - r.begin;
            assert(total == entries_.size() && "pipeline range table drift");
        }
#endif
    }

    // 注册压实（原语义逐位保留）：只清**本段**里已被切换作废的旧条目（惰性作废 +
    // 注册时回收，同 TimedBucket）。谓词限定 (phase, owner) —— 其他段的过期条目
    // 照旧等它们自己的下一次注册（原分桶压实口径）。erase_if 谓词拿到 const 元素，
    // 堆盒释放收集后做。
    void compact(int phase_idx, int owner, int valid_id) {
        std::vector<std::function<void(BattleContext*, int)>*> doomed;
        std::erase_if(entries_, [&](const DamageEffect& e) {
            if (e.phase != static_cast<unsigned char>(phase_idx)
                || e.owner != static_cast<unsigned char>(owner)) {
                return false;
            }
            if (!e.team && e.valid_id != valid_id) {
                doomed.push_back(e.closure);
                return true;
            }
            return false;
        });
        rebuild_ranges();
        for (auto* box : doomed) {
            delete box;
        }
    }

    void release_closures() {
        for (DamageEffect& e : entries_) {
            delete e.closure;
            e.closure = nullptr;
        }
    }
};

#endif // DAMAGE_PIPELINE_H
