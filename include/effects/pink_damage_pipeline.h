#ifndef PINK_DAMAGE_PIPELINE_H
#define PINK_DAMAGE_PIPELINE_H

#include <effects/battle_callback_copy.h>
#include <cstring>
#include <stdexcept>
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <vector>

class BattleContext;

/**
 * PinkDamageResolved - 一段粉伤的结算上下文
 *
 * **一段 = 一次 `deal_pink_damage` 调用**。这是「多段粉」的全部含义：
 * 官方每个"1回合做N次固定伤害"都是**逐段独立结算**的——
 *   `300×0.65 + 300×0.65 + 300×0.65 + 300×0.65`，而不是 `(300+300+300+300)×0.65`
 * （reference L445；差异来自每段各自的取整）。
 * 因为每段都要各自过一次抗性取整 / 特效免减 / 护罩 / 阈值检测，
 * 引擎端的结构性保证就是：**每次调用都重置本结构、跑完整条管线、当场落到体力**，
 * 不累积、不合并、不延迟。多段粉因此不需要任何"段计数"字段。
 *
 * 字段语义：
 *   - `raw`：本段原始量，**未受任何免减**（PERCENT 进管线前已换算成具体数值）。
 *     粉转真按 `raw` 转（官方口径：转的是原始伤害量，不是被减免后的量）。
 *   - `final`：本段**当前**结算值，流经各阶段被读写——效果读写的就是它。
 *   - `absorbed`：被护罩吃掉的部分。`>0` 说明护罩参与了本次结算 —— 这是
 *     "护罩算不算受到伤害"的**唯一**判据（见 EVENT_TAKE_PINK_DAMAGE 与粉转真的例外规则）。
 *   - `tier`：固定 / 百分比两档（决定抗性走哪一侧，见 PinkDamageTier）。
 */
/**
 * PinkDamageTier - 粉伤档位（**只分两档**）
 *
 * `DamageKind::PERCENT` 在入口已换算成具体数值，于是它与 `PERCENT_VALUE` 在抗性/护罩侧
 * 完全同类（`PERCENT_VALUE` 只是"值由来源算好"的百分比伤害）——两档就是固定 / 百分比。
 * 抗性因此分型：固定走固定抗性、百分比走百分比抗性（官方：暴击/固定/百分比三种抗性）。
 *
 * ⚠️ 这里刻意**不直接存 `DamageKind`**：粉伤管线不需要知道"这是红伤还是真伤"，
 *    存进来只会让 `PinkDamageResolved` 依赖 `primitives/battle_primitives.h`，
 *    而那个头文件是包含 `battleContext.h` 的（会成环）。入口换算好档位即可。
 */
enum class PinkDamageTier {
    FIXED,    // 固定伤害
    PERCENT,  // 百分比伤害（含 PERCENT_VALUE：值已算好，但仍走百分比抗性/护罩）
};

struct PinkDamageResolved {
    int target = -1;
    int actor = -1;
    PinkDamageTier tier = PinkDamageTier::FIXED;
    int raw = 0;
    int final = 0;
    int absorbed = 0;
    // **粉转真·真伤量**：本段要改以真实伤害结算的数值（0 = 不转）。
    // 由注册在 `PINK_TO_TRUE_IMMUNE` / `PINK_TO_TRUE_UNHARMED` 检测点上的效果**自己**决定
    // （等量 / 固定值 / 按阈值），`run_pink_damage` 在管线跑完后照它发真伤。
    // ⚠️ **没有全局开关**（曾有一个 `ctx->pink_to_true[2]` bool，已删）：粉伤是**即时结算**的，
    //    每个效果自己跑完管线的瞬间就能读到本结构——"谁转的、转多少、按什么判"全在调用方，
    //    于是"上一个效果附带的粉转真串给下一个效果"结构上不可能发生。
    int true_damage = 0;
    // **粉转护罩**：本段改以护罩结算（`PINK_TO_HOOD` 检测点）。**暂无生产者**。
    bool to_hood = false;
    // 读法（效果在**自己的 deal_pink_damage 调用返回后**直接查，即时结算 = 结果就在眼前）：
    //   `final > 0`              → 真的受到粉伤了（这一段结算到本体）
    //   `final <= 0 && absorbed == 0` → 被免疫/抗性/免减挡下（**免疫型**粉转真的判据）
    //   `absorbed > 0`           → 护罩参与了；`final <= 0` 即"护罩吃光 → 没受到"（**未受到型**）
    //   `raw`                    → 本段原始量（转真按它转）
};

/**
 * PinkDamagePhase - 粉伤结算节点（有序）
 *
 * 粉伤**不走红伤管线**（`DamagePipeline`）：它没有攻击方/技能/克制/暴击那一套输入，
 * 也不吃红伤的点数减伤/百分比减伤/锁伤。两者共有的只有"值在一个有序阶段表里被读写"
 * 这个形状，所以这里是一条**独立的、更短的**管线。
 *
 * 顺序取自《赛学必修8—免疫粉伤》的**流程图**（reference 文章配图，2026-09-15 核对）：
 *
 *     每受到1次固定伤害或者百分比伤害
 *       → 抗性免减粉伤
 *       → 免疫粉伤 / 免疫并反弹粉伤
 *       → 百分比免减粉伤
 *       → 粉伤提升 n%   ──┬─→ 粉转护罩（检测点）
 *       │                 └─→ 粉转真·免疫粉伤（检测点）
 *       → 护罩免减粉伤   ────→ 粉转真·未受到粉伤（检测点）
 *       → 本次最终受到的粉伤
 *     另有「星皇之怒无视区间」横跨 免疫 → 百分比免减 → 粉伤提升 → 护罩（**不含抗性免减**）。
 *
 * ★ **两个粉转真的位置**（配图的箭头指向，别凭直觉排）：两个检测点都是**分支**，
 *   「粉转真·免疫粉伤」挂在 **护罩之前**（被免疫/免减削到 0，根本没走到护罩）；
 *   「粉转真·未受到粉伤」挂在 **护罩之后**（护罩吃完了才谈得上"没受到"）。
 *   ——顺序反了语义就不成立，所以这里各给一个独立阶段，谁也别挤在 DETECT 里。
 *
 * ★ 与 L463 乘算链 `×(1−抗性免减)×(1−技能特效免减)×(1−魂印特效免减) − 护罩值` 一致
 *   （"百分比免减"= 特效免减；护罩最后）。
 * ★ **增粉（粉伤提升 n%）排在所有免减之后、护罩之前** —— 这一点最初放错了（曾置于链首）。
 *   顺序可观测：`(X − 抗性 − 免减) × (1+n%)` ≠ `X × (1+n%) − 抗性 − 免减`。
 * ★ 文章正文的补充更正：「上面这图的二个粉转真，顺序搞错了。应该是**未受到在前，免疫在后**」
 *   —— 两个检测点是并列的，不是先后。
 *
 * ⚠️ `kOrder` 是**一个可改常量**：实测口径若有出入，改一行顺序即可，不用动任何回调。
 *
 * ⚠️ **两个粉转真检测点与引擎的落点**：
 *   · *粉转真·免疫粉伤*（免疫/抗性/免减把 `final` 削到 0，**还没走到护罩**）—— 这就是
 *     `pink_to_true[target]` 的作用点，落点在 `run_pink_damage` 的 `final <= 0` 早退处，
 *     用 `absorbed == 0` 把"被免减挡下"和"被护罩吃掉"分开（后者护罩已经吃过值）。
 *     ⚠️ 真伤**直通护盾/护罩**，所以被转掉的那一段**不消耗护罩** —— 与检测点在护罩之前一致。
 *   · *粉转真·未受到粉伤*（护罩吃光后没落到本体）—— 属**免粉补偿**一族，效果侧挂
 *     `EVENT_TAKE_PINK_DAMAGE` 的**缺席**来判（该事件只在真正扣到本体时才发），不在这里。
 *     ⚠️ 这正是"被护罩抵消粉伤 → 以为没受到 → 又追加一段真伤"那条口径的成因（类1 只看体力）。
 *   · *粉转护罩*（把这次粉伤转成护罩）—— **未做**。
 *
 * ⚠️ **星皇之怒无视区间**：该区间横跨 免疫/免减/增粉/护罩但**不含抗性**。
 *    引擎现有的 `ws.ignore_shield[actor]` 只让 `HOOD` 跳过（范围偏窄）。
 *    要完整表达需要一条**粉伤侧凭证**（区别于红伤的 697/699），待做——别拿 `ignore_shield`
 *    硬撑，它现在只够覆盖护罩那一格。
 *
 * ⚠️ **取整**：抗性免减的官方算法是 `伤害量 − 伤害量×抗性`（乘法**向下**取整，
 *    reference L84）——所以 `final -= final * resist / 100` 是对的（等价于向上去整）。
 *    多段粉逐段跑这条式子，"每段各取整一次"就是多段粉与合并结算的唯一差别。
 *
 * ⚠️ **抗性 100% 免粉 与 效果减粉 不做区分**（用户 2026-09-15 口径）：
 *    对"免粉补偿"这类检测而言，两者等价——检测只看**体力有没有下降**。
 *    所以本管线里 免疫 / 抗性 / 特效免减 都只是把 `final` 削到 0，
 *    没有任何"是不是被挡下了"的分类字段（`absorbed` 除外，它专指护罩）。
 */
enum class PinkDamagePhase {
    RESIST,        // 抗性免减（固定/百分比分型；逐段取整）—— **链条第一位**
    IMMUNE,        // 免疫粉伤 / 免疫并反弹粉伤（次数型免疫，与"挡伤"同一条 RuleCenter 路）
    REDUCE_EXTRA,  // 百分比免减——技能特效免减 + 魂印特效免减（**乘法**，与抗性连乘）
    AMP,           // 粉伤提升 n%——"受到的固定/百分比伤害提升X%"一族（加法与乘法由效果自定）
    PINK_TO_HOOD,  // **粉转护罩 检测点** —— 把本段粉伤转成护罩。⚠️ **暂无生产者**，阶段先留着
    PINK_TO_TRUE_IMMUNE,    // **粉转真（免疫粉伤）检测点** —— 被免疫/免减削到 0 → 转真伤
    CAP,           // 上限/锁伤——"受到的粉伤不超过X点"；沧岚 2343「不超过此护盾的数值」
    HOOD,          // 护罩免减粉伤——**消费护罩**（算完所有免减/增粉/转护罩之后）
    PINK_TO_TRUE_UNHARMED,  // **粉转真（未受到粉伤）检测点** —— 护罩吃完仍无剩余落到本体
    FINAL,         // 本次最终受到的粉伤（终点，读点）
};

// ── P2 克隆优化：条目描述符（trivially copyable；与红伤管线同构，见 damage_pipeline.h）──
// 三种回调形态与红伤管线一致（无捕获→描述符直注 / 捕获迁移 payload / 堆盒后备），
// 捕获检测在裸可调用体上做（无捕获 lambda 装箱后 target<函数指针> 恒空，见红伤头注）。
struct PinkPayload {
    static constexpr std::size_t kCapacity = 32;
    unsigned char bytes[kCapacity] = {};

    template <class T>
    void store(const T& value) {
        static_assert(sizeof(T) <= kCapacity, "pink payload overflow: shrink the capture set");
        std::memcpy(bytes, &value, sizeof(T));
    }
    template <class T>
    T load() const {
        static_assert(sizeof(T) <= kCapacity, "pink payload overflow: shrink the capture set");
        T value;
        std::memcpy(&value, bytes, sizeof(T));
        return value;
    }
};

inline void pink_direct_invoke(BattleContext* ctx, int owner, PinkPayload& payload) {
    const auto fn = payload.load<void (*)(BattleContext*, int)>();
    if (fn) {
        fn(ctx, owner);
    }
}

/**
 * PinkDamagePipeline - 粉伤结算管线
 *
 * 每阶段每方一个效果段；run 按阶段序执行，读写 `ctx->resolvedPink`。
 *
 * **owner 桶语义**（与红伤管线同款，回调里自判）：
 *   - 增粉（AMP）从**来源方**桶读（`bucket_owner == resolved.actor`）；
 *   - 抗性/特效免减/上限/护罩从**承受方**桶读（`bucket_owner == resolved.target`）；
 *   - run 每阶段按 `{actor, target}` 顺序各走一趟（`actor == target` 或 `actor < 0` 时只走一趟，
 *     不像红伤那样恒走两趟——粉伤可以自伤、也可以无源）。
 *
 * ⚠️ **本管线暂不消费 `damage_suppress_mask`**：官方"使对手挡伤失效"（蚀砚之泪≥4滴）枚举的
 *    是弹伤/免伤/挡伤/受高伤转化，**没有护罩**；粉伤侧的抑制口径目前是空白。
 *    宁可让类别字段先只作声明，也不要照搬红伤的掩码语义凭空发明一条机制。
 *    将来若拿到口径，在 `run` 里按 `category` 跳过即可（红伤 `DamagePipeline::run` 同款两行）。
 *
 * ⚠️ 目前**零注册**的阶段（阶段在、生产者未做，别当成 bug）：`PINK_TO_HOOD` / `CAP` / `FINAL`，
 *    以及 `AMP` / `PINK_TO_TRUE_UNHARMED`（只有测试探针）。它们的生产者是具体效果
 *    （增粉一族、锁粉一族、免粉补偿一族），凭空造 ws 字段等于替官方定语义——
 *    效果直接注册进桶即可（见 693 在红伤 AMP_EXTRA 的做法）。
 *
 * P2 存储：红伤管线同款——描述符条目扁平向量 + 段游标表，clone_into = 单次分配 + memmove。
 */
class PinkDamagePipeline {
public:
    static constexpr int kPhaseCount = 10;

    PinkDamagePipeline() = default;
    PinkDamagePipeline(const PinkDamagePipeline&) = delete;
    PinkDamagePipeline& operator=(const PinkDamagePipeline&) = delete;
    ~PinkDamagePipeline() { release_closures(); }

    // valid_id / team：生命周期，语义与 `DamagePipeline::register_effect` 完全一致
    //   （epoch 作废 + TEAM 免切换）。粉伤桶同样不在时点桶里，所以**必须**有这一层，
    //   否则注册进来的条目会一直留到 clearAllEffects（用户 2026-09-15 发现的漏）。
    // 形态①/③：裸可调用体注册（对外语义不变）。红伤管线同款模板分发。
    template <class Fn>
    void register_effect(PinkDamagePhase phase, int owner,
                         Fn&& fn,
                         int valid_id = 0, bool team = false,
                         BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        if (owner < 0 || owner > 1) {
            return;
        }
        compact(static_cast<int>(phase), owner, valid_id);
        if constexpr (std::is_convertible_v<Fn, void (*)(BattleContext*, int)>) {
            void (*const direct)(BattleContext*, int) = fn;
            PinkPayload payload;
            payload.store(direct);
            insert(static_cast<int>(phase), owner,
                   PinkDamageEffect{&pink_direct_invoke, payload, nullptr, valid_id,
                                    0, 0, team, copy == BattleCallbackCopy::Audited});
        } else {
            auto box = std::function<void(BattleContext*, int)>(std::forward<Fn>(fn));
            if (const auto* direct = box.target<void (*)(BattleContext*, int)>()) {
                PinkPayload payload;
                payload.store(*direct);
                insert(static_cast<int>(phase), owner,
                       PinkDamageEffect{&pink_direct_invoke, payload, nullptr, valid_id,
                                        0, 0, team, copy == BattleCallbackCopy::Audited});
                return;
            }
            insert(static_cast<int>(phase), owner,
                   PinkDamageEffect{nullptr, {}, new std::function<void(BattleContext*, int)>(std::move(box)),
                                    valid_id, 0, 0, team,
                                    copy == BattleCallbackCopy::Audited});
        }
    }

    // 形态②：描述符直注（捕获迁移进 payload 的调用点）。invoke 不得为空。
    void register_effect(PinkDamagePhase phase, int owner,
                         void (*invoke)(BattleContext*, int, PinkPayload&),
                         const PinkPayload& payload,
                         int valid_id = 0, bool team = false,
                         BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        if (owner < 0 || owner > 1 || !invoke) {
            return;
        }
        compact(static_cast<int>(phase), owner, valid_id);
        insert(static_cast<int>(phase), owner,
               PinkDamageEffect{invoke, payload, nullptr, valid_id,
                                0, 0, team, copy == BattleCallbackCopy::Audited});
    }

    // 克隆（BattleClone::owned_from_pause 的 build 段调用）：全条目审计位可克隆才放行。
    // 描述符段一次 memmove 级拷贝；捕获闭包盒条目逐条深拷（红伤管线同款，原语义）。
    bool clone_into(PinkDamagePipeline& destination) const {
        for (const PinkDamageEffect& effect : entries_) {
            if (!effect.clone_copyable) return false;
        }
        auto copy = entries_;
        for (PinkDamageEffect& effect : copy) {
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
    void hand_off(PinkDamagePipeline& destination) {
        destination.entries_ = std::move(entries_);
        destination.ranges_ = ranges_;
        entries_.clear();
        ranges_ = {};
    }

    /**
     * run - 按阶段序执行双方粉伤效果。`actor` 可为 -1（无源粉伤）。
     * 效果通过 `ctx->resolvedPink` 读取/修改当前结算值。
     */
    void run(BattleContext* ctx, int actor, int target);

    void clear() {
        release_closures();
        entries_.clear();
        ranges_ = {};
    }

    // ⚠️ **顺序即机制**：改这里就是改机制（见 PinkDamagePhase 的长注释）。
    static constexpr PinkDamagePhase kOrder[kPhaseCount] = {
        PinkDamagePhase::RESIST,        // 抗性免减
        PinkDamagePhase::IMMUNE,        // 免疫粉伤 / 免疫并反弹
        PinkDamagePhase::REDUCE_EXTRA,  // 百分比免减（乘法）
        PinkDamagePhase::AMP,           // 粉伤提升 n%（**在免减之后**）
        PinkDamagePhase::PINK_TO_HOOD,          // 粉转护罩 检测点（暂无生产者）
        PinkDamagePhase::PINK_TO_TRUE_IMMUNE,   // 粉转真·免疫粉伤 检测点
        PinkDamagePhase::CAP,                   // 上限/锁伤
        PinkDamagePhase::HOOD,                  // 护罩免减（消费护罩）
        PinkDamagePhase::PINK_TO_TRUE_UNHARMED, // 粉转真·未受到粉伤 检测点
        PinkDamagePhase::FINAL,                 // 本次最终受到的粉伤
    };

private:
    struct PinkDamageEffect {
        using Invoke = void (*)(BattleContext*, int owner, PinkPayload& payload);
        Invoke invoke = nullptr;
        PinkPayload payload{};
        std::function<void(BattleContext*, int)>* closure = nullptr;  // 捕获闭包后备
        int valid_id = 0;
        unsigned char phase = 0;
        unsigned char owner = 0;
        bool team = false;
        bool clone_copyable = false;
    };

    // (phase, owner) 段游标；段内 = [begin, end)，保持注册序。
    struct Range {
        uint32_t begin = 0;
        uint32_t end = 0;
    };

    // ── ABI 尺寸锚（零布局变化，零 ABI bump；红伤管线同款，见 damage_pipeline.h）──
    struct AbiAnchor {
        std::array<std::array<std::vector<PinkDamageEffect>, 2>, kPhaseCount> legacy;
    };
    static constexpr std::size_t kFlatBytes =
        sizeof(std::vector<PinkDamageEffect>) + sizeof(std::array<Range, 2>) * kPhaseCount;
    static_assert(kFlatBytes <= sizeof(AbiAnchor),
                  "flat pipeline storage must not outgrow the legacy bucket layout");

    std::vector<PinkDamageEffect> entries_;
    std::array<std::array<Range, 2>, kPhaseCount> ranges_{};
    unsigned char abi_pad_[sizeof(AbiAnchor) - kFlatBytes] = {};   // ABI 锚补齐（勿用）

    void rebuild_ranges() {
        for (auto& phase : ranges_) {
            for (auto& r : phase) {
                r.begin = 0;
                r.end = 0;
            }
        }
        for (const PinkDamageEffect& e : entries_) {
            ++ranges_[e.phase][e.owner].end;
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

    void insert(int phase_idx, int owner, PinkDamageEffect&& entry) {
        entry.phase = static_cast<unsigned char>(phase_idx);
        entry.owner = static_cast<unsigned char>(owner);
        const uint32_t at = ranges_[phase_idx][owner].end;
        entries_.insert(entries_.begin() + at, std::move(entry));
        rebuild_ranges();
    }

    void compact(int phase_idx, int owner, int valid_id) {
        std::vector<std::function<void(BattleContext*, int)>*> doomed;
        std::erase_if(entries_, [&](const PinkDamageEffect& e) {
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
        for (PinkDamageEffect& e : entries_) {
            delete e.closure;
            e.closure = nullptr;
        }
    }
};

#endif // PINK_DAMAGE_PIPELINE_H
