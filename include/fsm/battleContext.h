#ifndef __battleContext_H
#define __battleContext_H

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <cstdio>
#include <vector>
#include <utils/flat_storage.h>
#include <functional>
#include <array>
#include <map>
#include <algorithm>
#include <mutex>
#include <initializer_list>
#include <optional>
#include <span>
#include <utils/sbs_rand.h>

#include <abnormal-system/abnormal-types.h>
#include <entities/seer-robot.h>
#include <fsm/battleWorkspace.h>
#include <effects/continuousEffect.h>
#include <effects/timed_bucket.h>
#include <effects/rule_center.h>
#include <effects/event_center.h>
#include <effects/damage_pipeline.h>
#include <effects/pink_damage_pipeline.h>
#include <effects/trait_state.h>
#include <effects/common_trait_effects.h>
#include <effects/spirit_lifecycle.h>
#include <effects/state_tape.h>
#include <entities/soul_mark.h>
#include <fsm/state.h>
#include <fsm/binary_chance.h>

// ── #7 追捕审计环（仅 SBS_FUZZ_AUDIT 构建启用；2026-11-06）──────────────────
// attack_boost_grants 的 grant/consume/stage 三类操作落进程级环形缓冲
//（函数局部 static → 全 TU 单例，含插件 dylib——ODR 一致要求同构建配置
// 全目标同宏，sanitizer 变体在 CMakeLists 统一定义）。ASan 死亡回调倒序
// 打印最近轨迹，#7 的每个新样本自带"谁在何时把向量置成什么状态"的证据链。
#ifdef SBS_FUZZ_AUDIT
#include <cstdio>
#include <cstddef>
struct AbAuditEntry {
    const void* ctx;
    int op;        // 0=grant 1=consume 2=stage
    int owner;
    int size;
    const void* data;
    unsigned seq = 0;   // 进程级绝对序号（时序无歧义）
};
struct AbAuditRing {
    AbAuditEntry ring[128];
    int idx = 0;
};
inline AbAuditRing& ab_audit_ring() {
    static AbAuditRing r;   // 函数局部 static → 全 TU（含插件 dylib）单例
    return r;
}
inline void ab_audit(const void* ctx, int op, int owner, std::size_t size,
                     const void* data) {
    AbAuditRing& r = ab_audit_ring();
    r.ring[r.idx % 128] =
        AbAuditEntry{ctx, op, owner, static_cast<int>(size), data,
                     static_cast<unsigned>(r.idx)};
    ++r.idx;   // seq 绝对序号随 entry 一并存 → dump 时时序无歧义
}
inline void ab_audit_dump() {
    // 死亡回调上下文：fprintf 可用（ASan 同步调用，非 signal）
    const AbAuditRing& r = ab_audit_ring();
    const int n = r.idx < 128 ? r.idx : 128;
    std::fprintf(stderr, "[AB-AUDIT] last %d (op: 0=grant 1=consume 2=stage)\n", n);
    for (int k = n - 1; k >= 0; --k) {
        const AbAuditEntry& e = r.ring[(r.idx - 1 - k + 128000) % 128];
        std::fprintf(stderr, "[AB-AUDIT]   seq=%u ctx=%p op=%d owner=%d size=%d data=%p\n",
                     e.seq, e.ctx, e.op, e.owner, e.size, e.data);
    }
}
#else
inline void ab_audit(const void*, int, int, std::size_t, const void*) {}
inline void ab_audit_dump() {}
#endif


// Forward declarations
class BattleFsm;
class IControlBlock;

enum class EffectContainer {
    Skill,
    SoulMark,
    Set,
};


// 阅读入口：本类保存对局数据，不保存当前 handler 的调用栈。
// 回合内字段看 BattleWorkspace；推进顺序看 BattleFsm::run；
// 想复制并续跑则从 <fsm/battle_clone.h> 开始，不从字段表手写拷贝。
class BattleContext {
private:
    // 单对局拥有独立序列；同一 context 的访问仍须由调用方串行化。
    SbsRng rng_;

public:
    // Read-only diagnostics and test oracle snapshots; live draws go through chance APIs.
    const SbsRng& rng() const noexcept { return rng_; }
    // Registering a site does not grant clone admission.
    int choose_weighted(std::span<const ChanceOption> options, ChancePoint& site,
                        ChanceSingleton singleton = ChanceSingleton::SkipDraw,
                        ChanceDraw draw = ChanceDraw::Uniform);
    bool roll_binary_percent(int percent, BinaryChancePoint& site,
                             ChanceSiteKind kind = ChanceSiteKind::ParsedPercent);
    bool roll_legacy_gate(int pass, int total, ChancePoint site, ChanceSingleton singleton);
    int choose_legacy_range(int low, int high, ChancePoint site, ChanceSingleton singleton);
    int choose_legacy_slot(std::span<const ChanceOption> options, ChancePoint site, ChanceSingleton singleton);
    int choose_legacy_rejection_slot(std::span<const ChanceOption> options, ChancePoint site);
    // Sample-only draws are counted but do not enter the replay trace or tree.
    int sample_weighted(std::span<const ChanceOption> options,
                        ChanceSingleton singleton = ChanceSingleton::SkipDraw,
                        ChanceDraw draw = ChanceDraw::Uniform);
    bool sample_percent(int percent);
    int sample_legacy_range(int low, int high, ChanceSingleton singleton);
    int sample_red_damage_variance() noexcept;
    // Setup only; reseeding during replay invalidates the branch.
    void seed_rng(unsigned int seed) noexcept { rng_.seed(seed); }

private:
    enum class ChanceTicket { Semantic, SampleOnly };
    std::uint32_t draw_chance_ticket(ChanceTicket ticket) noexcept;
    int choose_weighted_impl(std::span<const ChanceOption> options, ChancePoint* site,
                             ChanceSingleton singleton, ChanceDraw draw);
    void latch_chance_error() noexcept;

public:
    //--- 持久化核心数据 ---
    SeerRobot seerRobot[2];
    int on_stage[2];
    int roundCount;         // 当前回合数（用于效果过期判定）
    unsigned int uuid;
    State currentState;
    BattleFsm* m_fsm;

    //--- 临时工作层（每回合重置）---
    BattleWorkspace ws;

    //--- 当前在场精灵的异常状态结束回合 ---
    // 下标一层是对战方(0/1)，二层是异常状态 id。
    // 存的是”失效回合(exclusive end round)”：
    // currentRound < endRound 视为仍然生效。
    // 这里不放 workspace，因为 workspace 每回合都会 reset。
    std::array<std::array<int, kOfficialAbnormalStatusSlotCount>, 2> abnormal_status_end_round{};

    //--- 异常持续时间上限（per-side；0 = 无上限）---
    // 套装线 2026-09-19 圣芒佑界 476："自身进入的异常状态最高为2回合"。
    // apply_anomaly_impl 在时长落定后统一钳制（抗性标记/覆盖/落地全生效）。
    // 由效果激活时装一次（shengmang_476.cpp）；**clearAllEffects 复位为 0**（新对局无残留）。
    int anomaly_duration_cap[2]{0, 0};

    //--- 低段异常抗性惩罚（per side+slot；0 = 无惩罚）---
    // 「不高于 50% 的异常抗性减少 N%（包含全免%）」族的**通用数据面**（2026-11-06 曝
    // 印记首用，N=10）。apply_anomaly_impl [4] 把它传给
    // `Resistance::isResistantTo(anomaly_id, penalty)`：只作用于 >0 且 ≤50% 的抗性段
    // （全免% 与各抗性槽同规则），>50% 段与未配置抗性不受影响。
    // kernel 不认识具体印记——由印记插件在挂印/消逝时写、clearAllEffects 复位 0。
    // per-slot（不是 per-side）：曝绑到具体精灵且**下场保留**，同侧多只可各持各的。
    int anomaly_resist_low_penalty[2][6]{};


    //--- 回合类效果计数（O(1) 查询”是否有回合类效果”）---
    // 计数已下沉到各 TimedBucket 内部（与桶内容一处维护，不会不同步）。
    // 这里只做两桶求和，语义等同重构前的单一计数。

    //--- 回合效果版本号（epoch，用于 O(1) 断回合）---
    // 注册回合效果时 effect.valid_id_ = round_effect_valid_id[owner]
    // 断回合时 ++round_effect_valid_id[robotId] 即可使所有旧效果失效
    int round_effect_valid_id[2]{1, 1};  // 从 1 开始，避免和默认初始化的 0 混淆

    //--- 监听器版本号（epoch，用于 O(1) 切换作废监听器）---
    // 注册 watcher 时 watcher.valid_id_ = watcher_valid_id[owner]
    // 切换精灵时 ++watcher_valid_id[owner] 使该方所有 ON_STAGE 监听器失效（补偿不继承给新精灵）
    // 断回合不递增此号 → 被断补偿监听器在断回合后仍然存活（等响应本次断）
    int watcher_valid_id[2]{1, 1};

    //--- 伤害管线版本号（epoch，用于 O(1) 切换作废）---
    // 管线桶**不在时点桶里**，所以必须自带这一层，否则注册进去的条目会一直留到
    // `clearAllEffects`（用户 2026-09-15 发现的漏）。
    // ⚠️ 与 `round_effect_valid_id` **分开**：断回合目前不清管线条目
    //    （"断回合是否该解除此类技能免伤"口径未定，见 effect 525 的注释），
    //    单独一个 epoch 让"切换作废"先正确落地。
    int pipeline_valid_id[2]{1, 1};

    //--- 事件通道内核 ---
    // 全 context 唯一的事件中心。原语成功路径末尾 emit，FSM 在 State 桶后 drain 投递。
    // 断回合补偿 = 监听 EVENT_BREAK 的 watcher（经 register_break_callback 注册）。
    EventCenter event_center_;

    //--- 时点采样（事件带）---
    // FSM 在每个时点执行完、事件 drain 之后录一条采样。**纯只读观测**，
    // 关着的时候一个字节都不记、不影响任何判定（71 个场景用例默认关）。
    // 服务端对局通过 enable_tape(true) 打开；输出见 server 层的 on_fsm_paused。
    StateTape tape_;

    void enable_tape(bool on) {
        tape_.set_enabled(on);
        // 录制目标挂在事件中心上：投递时同步抄一份（与 watcher 看到的完全一致）。
        event_center_.set_delivery_sink(tape_.event_sink());
    }

    //--- 统一规则容器 ---
    // 免疫(纯查询) + 盔威封属/命中失效(消费) + ③层命中失效 合一。
    // 每条 ticket 显式带 source(挂载)/target(生效)；覆盖键 (source_owner,effect_id,category,subtype)。
    // 生命周期锚 source：施放方换宠清 ON_STAGE、断施放方回合清回合类封属。结构见 effects/rule_center.h。
    RuleCenter rule_center_;

    //--- 伤害修正管线 ---
    // 伤害值在 resolvedDamage 中流经 DamagePhase 节点，各阶段效果读写它。
    // 类别抑制（damage_suppress_mask）按效果类别跳过被抑制方的伤害效果。
    DamagePipeline damage_pipeline_;

    //--- 粉伤结算管线（**独立于红伤管线**，见 effects/pink_damage_pipeline.h）---
    // 每段粉伤（每次 deal_pink_damage）重置 resolvedPink 并跑一遍，当场落到体力。
    // "多段粉逐段独立结算"= 每次调用各跑一遍，不累积不合并。
    PinkDamagePipeline pink_damage_pipeline_;

    //--- 通用特性运行时层（登场槽 + 复制/抑制条目，见 effects/trait_state.h）---
    // own = 登场特性槽（sync_on_stage_trait 在 init_battle/perform_switch 拷入）；
    // copies/suppressions = 战斗内产生的复制（天女式）与抑制（扎克斯式）条目，
    // 查询时惰性判活（来源方登场槽 + epoch）。clearAllEffects 清空。
    TraitState trait_state_[2];

    //--- 插件战斗级共享存储（**通用机制**，内核不解释内容）---
    // 给插件放"跨效果/跨时点的战斗内标志"用（如某套 buff 接线是否已安装、某次结算的
    // 掷点结果）。key 由插件自约定；clearAllEffects 清空。pet 级状态请用
    // ElfPet::soulmark_storage（下场保留）/ on_stage_storage（本场上场）。
    FlatStorage plugin_storage;

    //--- K6 虚拟异常视图（2026-10-24 由 plugin_storage 魔数段 4699000 转正为一等字段）---
    // "视为不处于异常"类效果的层数记录：来源=效果 id，按方生效。写入走
    // CoreApi::set_anomaly_view_layers / 读取走 get_anomaly_view_layers；
    // has_active_anomaly（插件条件查询面）查询时拉取：任一来源层数 >0 → 该方视为
    // 不处于任何异常；层数被消耗归零 → 自然解除。内核结算面不走这里。
    struct AnomalyViewEntry {
        int effect_id = 0;
        int side = 0;
        int layers = 0;
    };
    std::vector<AnomalyViewEntry> anomaly_view_layers;

    //--- 上一回合先手权（T2，2026-10-05 决策清单 K4.3 用户裁定）---
    // preemptive_right 是 ws 字段、每回合 FMR 入口清零（handle_BattleFirstMoveRight），
    // "上回合谁先手"类判据此前只能各效果自记（K12 310：FMR 读当回合值+RC 收口进
    // plugin_storage）。本字段由 handle_BattleRoundCompletion 在回合完成时点快照
    // （早于下回合 FMR 的清零），跨回合稳定可读；RC 桶内读到的是"刚结束回合"的值。
    PreemptiveRight prev_round_preemptive_right = PreemptiveRight::NONE;

    //--- 效果参数解包错误登记（**通用机制**，2026-09-28 用户定稿）---
    // 插件 handler 的 args 解包不满足预期（数量不足/下标越界/布局不符）时**不得静默
    // return**——调 report_effect_arg_fault 登记（追加式，同时点多次出错各自成条，
    // 不覆盖）并置粘性标志（effect_arg_faulted 本局不复位）。FSM 在**时点跳转**处
    // 设检查点：把自上次检查点以来的登记格式化写 stderr（含参数内存排布快照）；
    // effect_arg_fail_fast=true（场景 harness 默认开）时检查点再把对局置 FINISHED
    // ——解包失效=假绿，fail-fast 才是真红。clearAllEffects 清空登记、标志复位。
    struct EffectArgFault {
        int effect_id = 0;          // 出错的效果 id
        int state = 0;              // 登记时的 FSM 时点（State 枚举值）
        int round = 0;              // 回合
        std::vector<int> int_args;  // 参数内存排布快照（原样，含前置占位）
        std::string note;           // 插件侧一句话（预期布局/缺什么）
    };
    std::vector<EffectArgFault> effect_arg_faults;
    bool effect_arg_faulted = false;   // 粘性：置位后本局不清（检查点依据）
    bool effect_arg_fail_fast = false; // 场景 harness 置 true：检查点处终止对局
    std::size_t effect_arg_reported_ = 0;   // 检查点上报游标（drain 用；下划线尾=内部）
    // 上限保护（性能护栏）：buggy 效果每次调用都登记时，vector/日志会被批量训练放大。
    // 超过上限不再追加条目，只累计省略数（粘性标志照置）——登记成本封顶 O(cap)。
    // 热路径本身零开销：guard 条件即原有静默分支；检查点 = 每时点跳转一次 bool 判断。
    static constexpr std::size_t kEffectArgFaultCap = 200;
    std::size_t effect_arg_faults_suppressed = 0;   // 超上限后被省略的登记数（累计）
    void report_effect_arg_fault(int effect_id, const int* args, int count,
                                 std::string note) {
        effect_arg_faulted = true;
        if (effect_arg_faults.size() >= kEffectArgFaultCap) {
            ++effect_arg_faults_suppressed;
            return;
        }
        EffectArgFault f;
        f.effect_id = effect_id;
        f.state = static_cast<int>(currentState);
        f.round = roundCount;
        if (args != nullptr && count > 0) {
            f.int_args.assign(args, args + count);
        }
        f.note = std::move(note);
        effect_arg_faults.push_back(std::move(f));
    }
    // FSM 检查点：把未上报的登记写 stderr（返回本次上报条数；0 = 无新错误）。
    // fail_fast 且有新错误 → 对局置 FINISHED（报告写完再置，日志顺序确定）。
    int drain_effect_arg_faults() {
        const std::size_t reported = effect_arg_reported_;
        if (effect_arg_faults.size() <= reported) {
            return 0;
        }
        for (std::size_t i = reported; i < effect_arg_faults.size(); ++i) {
            const EffectArgFault& f = effect_arg_faults[i];
            std::fprintf(stderr,
                         "[EFFECT-ARG-FAULT] effect=%d state=%d(round %d) int_count=%zu"
                         " args=[%s] note: %s\n",
                         f.effect_id, f.state, f.round, f.int_args.size(),
                         [&] {
                             std::string s;
                             for (std::size_t k = 0; k < f.int_args.size(); ++k) {
                                 s += std::to_string(f.int_args[k]);
                                 if (k + 1 < f.int_args.size()) s += ',';
                             }
                             return s;
                         }().c_str(),
                         f.note.c_str());
        }
        const int fresh = static_cast<int>(effect_arg_faults.size() - reported);
        effect_arg_reported_ = effect_arg_faults.size();
        if (effect_arg_faults_suppressed > 0) {
            std::fprintf(stderr,
                         "[EFFECT-ARG-FAULT] …另有 %zu 条登记因超过上限 %zu 条被省略"
                         "（粘性标志已置，效果在本局继续静默跳过）\n",
                         effect_arg_faults_suppressed, kEffectArgFaultCap);
        }
        if (effect_arg_fail_fast) {
            std::fprintf(stderr,
                         "[EFFECT-ARG-FAULT] fail_fast: 对局在时点跳转检查点终止"
                         "（state=%d round=%d，累计 %zu 条）\n",
                         static_cast<int>(currentState), roundCount, effect_arg_faults.size());
            currentState = State::FINISHED;
        }
        return fresh;
    }


    //--- 无效技能出口的通用结算钩子（**通用机制**）---
    // 打盔/龙威/miss 使 SKILL_INVALID 时，攻击伤害处理器默认零伤害早退；但存在
    // "无效也照常造成伤害"的效果（魔王咒怨保底：无需命中、有盔龙威无穿透也造成）。
    // FSM 在无效出口（变威力路径未接管时）逐个调用：返回 true = 需要按当前条件
    // 重算并结算一次伤害（FSM 负责执行 stage+finish；是否真的造成伤害由管线里的
    // 效果自己决定）。clearAllEffects 清空。
    std::vector<std::function<bool(BattleContext*, int attacker)>> invalid_skill_damage_hooks;

    //--- 秒杀转化/短路标记（咤克斯式，**秒杀族通用**，不限于特性瞬杀）---
    // 官方口径（机制解析—湮灭之主·咤克斯）：「自身位于出战背包时，**对方的秒杀效果改为：
    // 使咤克斯获得1层魔王咒怨**」——瞬杀特性/技能秒杀/弹控秒杀照常触发，但"体力归零"
    // 不执行，转化为标记方的收益。force_hp_to_zero 每次调用都查这个标记：
    //   true  → 短路：不归零，EVENT_HP_TO_ZERO 以 blocked=true emit（转化方 watcher 收事件 +1 层）；
    //   false → 正常归零，blocked=false。
    // ⚠️ 生命周期由效果自己维护（官方实测：咤正常死亡不影响、被消逝才失效）——
    //    这里只提供开关；per-side。
    bool hp_zero_converted[2]{false, false};

    //--- 每方技能使用序号（战斗级，跨回合累计）---
    // 每次**真的执行了一次技能**主流程（resolve_skill_execution）自增 1；嗑药/被控/切宠
    // 不经过主流程则不动。"连续使用"类效果（effect 9 水晶烈冲）用它判连用：
    // 本次序号 == 上次记录 +1 且同一技能 → 连用继续；序号有跳变（中间用过别的技能）→ 断连；
    // 嗑药回合序号不动 → 天然不断连（用户 2026-09-17 嗑药口径的自然推论）。
    // clearAllEffects 清零（新对局无残留）。
    int skill_use_seq[2]{0, 0};

    /**
     * 置/清某方的"秒杀转化"标记（咤克斯式效果在战斗开始/登场时置位）。
     */
    void set_hp_zero_conversion(int target_side, bool converted) {
        if (target_side < 0 || target_side > 1) {
            return;
        }
        hp_zero_converted[target_side] = converted;
    }

    // 「无视」凭证的作用路径见 `RuleCategory::PENETRATE_ATTACK` / `PENETRATE_ATTRIBUTE`
    //（授予走 `grant_penetration`，**由 RuleCenter 承载**；此处不再维护手写清单）。
        //--- 次数型攻击伤害增伤（"自身下N次攻击造成的伤害提升X%"类，31272王·酷烈风息 1256）---
    // 跨回合持久；成功使用攻击技能后消费（remaining-1，0 移除）。伤害结算累加该方 pct。
    struct AttackDamageBoost {
        int source_effect_id = -1;
        int remaining = 0;   // 剩余次数
        int pct = 0;         // 增伤 %（100 = 翻倍）
    };
    std::vector<AttackDamageBoost> attack_boost_grants[2];  // [授予方]

    //--- 本次技能使用是否暴击（query_usage 在 miss 后掷、damage 只消费；一次使用掷一次）---
    // 生命期跟"这次攻击"不跟回合（变威力重结算也要知道）；技能无效整段不执行也在盔上暴击。
    // 为什么放 context/为什么在此掷：详: 内核注#crit_happened
    bool crit_happened[2]{};

    //--- 魂印条件凭证信号（SET 端：魂印激活时设置，切换/清场清零）---
    bool force_execute_on_pp0[2]{};  // 魂印激活：使用 PP=0 技能时必定命中+强制执行（无为觉者 2260）
    bool ignore_pp[2]{};             // 魂印激活：PP=0 技能仍可选（不受PP限制）
    bool pp_reverse[2]{};            // 魂印激活：使用技能后 PP 反转（当前PP与已损失互换，无为觉者 2260）
    // **PP 保留**（琼华之庇，2026-09-25 语料 idx=94 口径"挂着1层印记可以跳掉帝天战佛"）：
    // [side][slot] = 该槽精灵持有琼华之庇——对手来源的清除/归零对该技能无效
    // （pp_zero_slot 消费），被清时按 blocked=true 发事件供莫妮卡魂印挂先制限制反应。
    // 标记在出战链授予成功时按队友槽位置位；庇"不会掉层"→ 不随切换/回合清理
    // （clearAllEffects 随对局重置）。莫妮卡自己不打标（庇只给队友）。
    bool pp_retain_pet[2][6]{};

    //--- 当回合无法行动（effect 39 族："若对手所选择的技能PP值为0则当回合对手无法行动"）---
    // 与控制异常的区别：被控**不跳过**额外行动时点（额外行动声明照常消费），
    // 无法行动**跳过**主流程且压制额外行动声明（用户 2026-09-22 口径，孑身诫实测）。
    // 生命周期：效果执行时置位，回合完成（ROUND_COMPLETION）清零。
    bool cannot_act_round[2]{};

    //--- 消耗全部体力印记（死亡印记：≠秒杀、免死不可见复活可见、每回合挂印者行动末自动结算一次）---
    // 场上作用域/非回合类/次数无限；目标切走或真死解除，挂印者下场同样失效；断回合不杀。
    // "赛学必修15"全口径（含白龙斩杀延后）：详: 内核注#hp_consume_marks
    struct HpConsumeMark {
        int marker_side = -1;        // 挂印者
        int marker_slot = -1;
        int target_side = -1;        // 被标者（印记所在）
        int target_slot = -1;
        int last_settled_round = -1; // 每回合只结一次（先/后手两个结算节点取先到）
    };
    std::vector<HpConsumeMark> hp_consume_marks;

    //--- 技能替换 pending（kFull 载体：米修莉式"下次技能转化为X"，见 SkillReplaceSource 注释）---
    // 住 context 不住 ws：kFull 须跨越"选择期(on_selected) → ROUND_START(reset) → 执行期"，
    // ws 载体会被中途清掉。生命周期：用后即耗（resolve_skill_execution 结算完消费）；
    // 换宠即清（invalidate_on_stage_effects，"印记绑定对手，下场不保留"）。
    // 消费方：on_selected 重定向（剥夺原技能固有先制）+ resolve_executing_skill（执行替换技能）。
    SkillReplaceSource pending_skill_replacement[2];

    //--- 精灵系别半持久化视图（当前在场精灵有效系别）---
    // 改系别效果（属性反转/龙琰类）写这里，跨回合保留（ws 每回合 reset 会清，故放 context）。
    // bound_slot 记录已绑定的精灵槽：sync_workspace_from_on_stage 在槽变化时从
    // pet.elementalAttributes 重基（开战首回合 bound=-1 自动基线；换宠自动重基），同槽则保留。
    int elf_element_view[2][2]{};              // 当前在场精灵有效系别
    int elf_element_view_bound_slot[2]{-1, -1};  // 已绑定槽（-1=未基线）

    //--- 粉伤相关临时状态（on-stage 作用域，切换/清场清）---
    // 注：**伤害抗性本体**（暴击/固定/百分比）已迁到 `ElfPet::damage_resist`（跨切换保留），
    //     计算时读 `ws.eff_*_resist_pct` 有效视图（见 BattleWorkspace 与 sync_damage_resist_view）。
    //     这里留的都是**效果授予的临时状态**，随切换作废是对的。
    int  pink_reduce_pct[2]{}; // 减粉%（百分比免减，固定+百分比通用）
    // 注：**免疫粉伤**不再有独立字段——走 RuleCenter 的次数型免疫票据
    //     （`ImmunityType::PINK_DAMAGE`，由粉伤管线 IMMUNE 阶段消费），与「挡伤」同一条路。
    // 注：**粉转真没有全局开关**（曾有的 `pink_to_true[2]` 已删）——粉伤即时结算，
    //     每个效果在自己的 `deal_pink_damage` 返回后读 `ctx->resolvedPink` 自行判定，
    //     或往管线的两个 `PINK_TO_TRUE_*` 检测点注册条目。见 pink_damage_pipeline.h。
    int  heal_mod_pct[2]{};    // 恢复效果修正%（正=提升，负=降低；封回血=-100 等价），heal 原语应用

    //--- 反弹/转化异常（on-stage 作用域）---
    std::array<std::map<int, int>, 2> anomaly_conversion;  // [目标] 入异常 id → 出异常 id（单跳转换），apply_anomaly 内查询

    //--- 能力等级（本体；on-stage 作用域，换宠清空；权威状态在本容器，公式读 ws.view_levels 视图）---
    // 索引 0..5 = 攻/特攻/防/特防/速/**命中**（6 槽无体力等级；槽5只进精度公式，两套索引别混）。
    // 拍板史/勘误/引注：详: 内核注#ability_levels
    static constexpr int kAbilityLevelSlotCount = 6;   // 0..5（5=命中）
    int ability_levels[2][kAbilityLevelSlotCount]{};

    // 事件带的等级数组宽度写死在 effects/state_tape.h（内核头不能反向依赖 context）。
    // 在这里钉住一致性：两处漂了就编译失败，而不是静默少采/多采几槽。
    static_assert(kSampleLevelSlots == kAbilityLevelSlotCount,
                  "state_tape.h 的 kSampleLevelSlots 必须与 kAbilityLevelSlotCount 一致");

    int& ability_level(int side, int stat) { return ability_levels[side][stat]; }
    int ability_level(int side, int stat) const { return ability_levels[side][stat]; }

    //--- 信仰对象（狂信 41 的配套状态）---
    // 定义与生命期依据见 abnormal-system/abnormal-types.h 的 FaithTarget 注释。
    // **存在当前在场精灵自己的 `soulmark_storage` 上**（下场保留）→ 三个访问器都读写 on-stage pet。
    // ⚠️ 读的是"这只宠的信仰对象是谁"，与"它此刻是否在场"无关；判"对手是否为信仰对象"要拿它
    //    跟 `on_stage[1-side]` 比（两段式），不要直接当布尔用。
    FaithTarget faith_target(int side) const {
        if (side < 0 || side > 1) {
            return FaithTarget{};
        }
        const ElfPet& pet =
            seerRobot[side].elfPets[on_stage[side]];
        const auto it = pet.soulmark_storage.find(kFaithTargetStorageKey);
        if (it == pet.soulmark_storage.end()) {
            return FaithTarget{};
        }
        const FaithTarget* t = storage_cast<FaithTarget>(&it->second);
        return t ? *t : FaithTarget{};
    }

    /** 写信仰对象。⚠️ 只由"狂信进入时的**条件写**"与"魂印的**强制改写**"两处调用，
     *  调用方自己决定要不要先判空（狂信判空、教皇魂印不判）。 */
    void set_faith_target(int side, int target_side, int target_slot) {
        if (side < 0 || side > 1) {
            return;
        }
        seerRobot[side].elfPets[on_stage[side]].soulmark_storage[kFaithTargetStorageKey] =
            FaithTarget{target_side, target_slot};
    }

    /** 信仰对象被指向的那只精灵是否就是 side **此刻在场上**的对手（狂信 41 的禁行动条件）。 */
    bool opponent_is_faith_target(int side) const {
        if (side < 0 || side > 1) {
            return false;
        }
        const FaithTarget t = faith_target(side);
        const int opp = 1 - side;
        return t.side == opp && t.slot >= 0 && t.slot == on_stage[opp];
    }

    //--- 本次执行所用技能的槽位（0..4；-1 = 未知/非技能动作）---
    // 与 battleFsm 的 `resolve_executing_skill` 同口径、同优先级：
    // ① context 的 `pending_skill_replacement`（米修莉式）→ ② `ws.skill_effect_source`
    // （艾欧丽娅式）→ ③ 玩家点的槽位 `roundChoice[..][1]`。
    // 用途：沉默(30)「第五技能**无效**」要判"本次打的是不是第五技能"——官方/语料按**替换后**的
    // 技能算（idx=51「同时转化为第五会受到沉默影响」），所以不能只读 roundChoice。
    int executing_skill_slot(int robotId) const {
        if (robotId < 0 || robotId > 1) {
            return -1;
        }
        const SkillReplaceSource* carriers[2] = {&pending_skill_replacement[robotId],
                                                &ws.skill_effect_source[robotId]};
        for (const SkillReplaceSource* src : carriers) {
            if (src->active && src->slot >= 0 && src->slot < 5) {
                return src->slot;
            }
        }
        const int chosen = roundChoice[robotId][1];
        return (chosen >= 0 && chosen < 5) ? chosen : -1;
    }
    /** 换宠/开战清除：一方全槽等级（含命中槽）归 0，并同步 ws 视图（视图是公式读取源）。 */
    void clear_ability_levels(int side) {
        if (side < 0 || side > 1) {
            return;
        }
        for (int i = 0; i < kAbilityLevelSlotCount; ++i) {
            ability_levels[side][i] = 0;
            ws.view_levels[side][i] = 0;
        }
    }

    //--- 场下源抑制场域（薇尔诗 2513，双方通用）：开启时"场下源→场上目标"效果被抑制 ---
    // 2513 程序置 true；死亡监控（EVENT_DEATH）清——on_exit 清不了（ROSTER 离场不清+跳时点）。
    // 消费面/判别轴/生命周期全注：详: 内核注#block_offstage_to_onstage
    bool block_offstage_to_onstage = false;

    //--- 每槽死亡已登记标记（per-slot：场下精灵也会死，per-side 表达不了各自死没死）---
    // 复位点 = perform_switch（登场那只）+ sync_pending_deaths（hp>0 已复活）。详: 内核注#pet_death_notified
    bool pet_death_notified[2][6]{};
    DefeatReactionPolicy pet_defeat_reactions[2][6]{};

    void reset_pet_defeat(int side, int slot) {
        pet_death_notified[side][slot] = false;
        pet_defeat_reactions[side][slot] = DefeatReactionPolicy::Normal;
    }

    // 统一查询：死亡裁定（defeat_pet / vanish）是否已登记本槽本次死亡。
    // 门控语义（2026-10-02 用户定稿）：死亡时点绝对权威——已裁定死亡的槽位，
    // 一切 HP 提升操作必须拒绝；唯一合法出口是 revive_pet（复位登记 + 写 HP）。
    // 免死/真2命走预死亡信号（death_interceptors，在裁决成立前拉起体力），
    // 不经过本标记。消费方：heal_impl（D2）、use_medicine、fuzz oracle。
    bool is_death_registered(int side, int slot) const {
        return side >= 0 && side <= 1 && slot >= 0 && slot < 6 && pet_death_notified[side][slot];
    }

    //--- 死亡拦截器（免死 / 真2命复活）---
    // defeat_pet 在判定死亡成立**之前**按序询问；返回 true 且目标 hp 已写回 > 0 → 不死。
    // ⚠️ 残留体力免死与复活是**两层**，对「消耗全部体力」可见性不同（官方 idx=339），
    //    用 DeathInterceptor::sees_hp_consume 区分，见 spirit_lifecycle.h 头注释。
    // clearAllEffects 清空。
    std::vector<DeathInterceptor> death_interceptors;

    // 登记仅在这次上场期间有效；不同来源按登记顺序，同来源刷新。
    void register_lethal_damage_hook(int owner, int slot, int source_effect_id, LethalDamageHook fn) {
        if (owner < 0 || owner > 1 || slot < 0 || slot >= 6 || on_stage[owner] != slot ||
            source_effect_id <= 0 || !fn) {
            return;
        }
        auto& hooks = lethal_damage_hooks_[owner];
        const LethalDamageBinding binding{slot, watcher_valid_id[owner], source_effect_id, fn};
        const auto it = std::find_if(hooks.begin(), hooks.end(), [source_effect_id](const auto& old) {
            return old.source_effect_id == source_effect_id;
        });
        if (it == hooks.end()) {
            hooks.push_back(binding);
        } else {
            *it = binding;
        }
    }

    // false：同步反应后本笔不再需要发旧版预死亡通知。
    bool dispatch_lethal_damage(const LethalDamageNotice& hit);

    //--- 额外精灵（独立容器，**不进 6 槽数组**）---    // 官方的三个状态 + "不在背包/不在场上/不在场下，只属于不在场"（idx=149）。
    // 代表性来源：魂帝咽咎尸骸（开局即有一条 DEAD 条目——**开局尸体不走死亡钩子**，
    // 从根上避开"游戏开始时获得的尸体不被消逝"那类 bug）、乔特鲁德黑白龙。
    // 本体死亡或被消逝不影响这里的条目（idx=149 #6）。clearAllEffects 清空。
    std::vector<ExtraSpirit> extra_spirits[2];

    // ── 双背包模型（精灵王线）：出战6格(BP选序,与编队排序无关) + 待命6格，均静态战斗中不变 ──
    // 待命快照由 Room 在 init_battle 前只读写入；standby_initialized=false = 直开对局全空。
    // boss 对局线与 BP 判据全注：详: 内核注#is_boss_challenge
    bool is_boss_challenge = false;
    // 对局维度（2026-09-28 三视角线）：pvp=true 时 custom_equip_stats 里 pve-only
    // 行不生效，反之亦然（双 1 行恒生效）。缺省 false = PVE（图鉴/Boss 主语境）。
    bool is_pvp_battle = false;
    bool standby_initialized = false;
    std::array<int, 6> standby_pet_ids[2]{};
    std::array<bool, 6> standby_is_spirit_king[2]{};   // 待命位：技能全集含效果 760
    std::array<bool, 6> standby_hp_consume_kit[2]{};   // 待命位：技能全集含效果 1551
    // "上只在场精灵"记录（圣莫最优系别用，2026-09-24）：perform_switch 换宠时把
    // 旧在场槽位/系别快照进来；开局 -1 = 无。只在此一处写，查询时拉取。
    int prev_on_stage_slot[2] = {-1, -1};
    std::array<int, 2> prev_on_stage_elem[2]{};   // [side] → {elem0, elem1}

    //--- 最近一次造成伤害的来源方（按槽）---
    // **死亡归因**用：EVENT_DEATH 的 actor = 击杀方，由此区分
    // 「自身击败对手后」（actor == 自己）与「己方其他精灵被击败后」（actor != 自己）
    // ——空元之录的空妄诗章归因条款正是这两条（初稿 idx=209）。
    // 只在**体力确实下降**（或秒杀归零）时写入；护盾完全挡下、目标已死不写（不覆盖上一次）。
    // clearAllEffects 清零。
    int last_damage_actor[2][6]{};

    //--- 「最后一次**真正落到体力**的伤害」记录（弹伤族数据源）---
    // 圣甲·盖亚式"死亡判定里弹伤"用：deal_damage / run_pink_damage 的落血点写入——
    // 0 血目标不再吃伤（deal_damage 入口拒绝）→ 到死亡漏斗时这份记录**就是致死那一刀**
    // （施加方 / 实际落体力值 / 伤害档位）。档位判定在读方：弹伤族只认 NORMAL（攻击红伤）
    // 与 ATTRIBUTE（属性直伤）——粉伤斩杀不弹（语料：回合结束粉斩杀机盖不弹）、真伤不弹；
    // 秒杀/消耗体力/效果归零走 DefeatCause 分流（DAMAGE 之外拦截器不响应）。
    // kind 存 static_cast<int>(DamageKind)（本头不反向依赖 primitives 头）。
    // clearAllEffects 清零。
    struct LastLandedHit {
        int actor = -1;
        int amount = 0;
        int kind = -1;
        bool valid = false;
    };
    LastLandedHit last_landed_hit[2][6]{};

    //--- 技能效果执行表 ---
    // TimedBucket 封装：注册/同源去重/时点执行/过期清理/epoch 作废/回合计数（见 effects/timed_bucket.h）。
    // 内层 key = (source_id << 32) | effect_id，同源同 effect 新注册自动覆盖旧。
    TimedBucket skills_effects;

    //--- 魂印效果执行表 ---
    // 与技能桶同类容器；执行顺序上魂印先于技能（execute_registered_actions）。
    TimedBucket soul_mark_effects;

    //--- 套装效果执行表（2026-09-19 套装线；第三类效果来源，执行序 魂印→套装→技能）---
    // 条目一律 TEAM 全队整场不变，不经 epoch 作废；clearAllEffects 清。注册 = activate_suits()。
    // 全注：详: 内核注#suit_effects
    TimedBucket suit_effects;

    // 第四类容器：**被动桶** —— 无须出手也执行的时点效果（2026-09-22）。
    // 动作流程时点（状态 6..13/16..23）对"本回合没出手"（嗑药/空操作/无法行动）的
    // owner 整条跳过魂印/套装/技能桶；本桶**不受该守门**，永随时点执行——
    // 消耗全部体力印记（死亡印记）的回合结算等"就算嗑药也会触发"的效果落这里。
    // 生命周期同魂印桶（TEAM/STAGE 由条目自定，走 epoch/cleanup 体系）。
    // 执行序：魂印 → 套装 → 技能 → 被动（最后：印记类结算在一切常规效果之后）。
    TimedBucket passive_effects;

    //--- 装备/套装静态数据（战斗级开战组装后只读；per-side——装备穿在赛尔身上效果全队）---
    // 激活判定=穿戴件数≥cloths全长（resolve_active_suits）；装备数值层直接落到精灵面板，不进桶。
    // 全注：详: 内核注#worn_equipment
    std::array<std::vector<int>, 2> worn_equipment{};
    std::array<std::vector<int>, 2> active_suits{};


    //--- 更新器桶（回合首时点执行）：活动魂印登记更新器，FSM 在 ROUND_COMPLETION 末尾执行重注册 ---
    // 为什么需要：once 节点出桶后，原重注册点(ROUND_START)在 CHOOSE 之后会迟到一拍。
    // 全注：详: 内核注#updater_effects
    TimedBucket updater_effects;

    // 正式击倒的生命周期清场；只由两个受害方死亡时点执行。
    TimedBucket death_cleanup_effects;
    void register_death_cleanup_effect(State trigger, int owner, std::unique_ptr<ContinuousEffect> effect);



    //--- 输入缓冲（FIFO）---
    // 背靠背存放若干个整包（每包 4 个 int，主机字节序）。FSM 在等输入的时点每次取走
    // **队首一包**解析，所以解析顺序 = 写入顺序：谁的包先写进来谁先被受理。双方中切的
    // 登场先后因此取决于"提交成功"的先后，而不是座位号或谁的轮次（2026-12-21 用户定稿）。
    //   * 写入方每写完一个包都应尝试让 FSM 续跑；FSM 只在缓冲区空时才真的等。
    //   * 多出来的包不报错，留在缓冲区，下次等输入时接着用。
    //   * 只有坏包报错：不足一个整包的残留、非法动作、该方本窗口已交过。
    // is_empty 是"没有待解析输入"的权威标志——正常房间开局时 m_buffer 预留 1024 字节，
    // 不能拿 size() == 0 当空。
    std::vector<char> m_buffer;
    bool is_empty = true;
    // 只保护 m_buffer / is_empty，与下面的 run_mutex 分开：一次推进可能连跑几十个时点，
    // 共用推进锁会把 IO 线程的"写缓冲区"挡在整段推进上。
    // 锁序：input_mutex 永远最内层——可以持 run_mutex 或控制块自己的锁再来取它，
    // **持它时不得再取任何别的锁**。多线程下一律走 push_input / pop_input / input_pending；
    // 直接读写上面两个成员只属于单线程调用方（场景/示例/fuzz 的 harness）。
    mutable std::mutex input_mutex;

    //--- 运行串行化 ---
    // 同一个 battle context 只能串行执行 run，避免多线程 post 导致并发状态破坏。
    std::mutex run_mutex;

    //--- 调试模式 ---
    bool debug_step_mode = false;                       // 单步执行模式：每执行一个状态就停
    std::unordered_set<int> breakpoints;                // 断点状态集合（存 int 便于序列化）

    //--- 控制块 ---
    IControlBlock* control_block_;
    int current_player_id_;  // 当前等待输入的玩家

    //--- 操作日志 ---
    // （moves_log_ 已于克隆优化 P1 删除，2026-11-29：全仓无读写消费者、纯死重；
    //   单源字段表同步摘除、manifest 已重录。）
    std::string operation_log_;

    //--- 每回合输入收集 ---
    // 训练模式下同一连接会顺序提交双方操作，先收齐再进入战斗链。
    std::array<bool, 2> operation_collected{};
    // 本收集窗口里**第一个提交成功**的一方（-1 = 还没有人交成）。只记事实，不裁决登场
    // 先后——首回合双方中切仍强制房主先登场（handle_OperationChooseSkillMedicament）。
    // "提交成功" = 通过合法性判定；先交了非法输入再重交的一方算后交。
    // 由收包处在该方 operation_collected 由假转真时写入，随 reset_operation_collection() 复位。
    std::int8_t first_submitted_side = -1;

    //--- 错误处理 ---
    static constexpr int MAX_ATTEMPTS = 3;
    int failed_attempts;

    //--- 便利引用 ---
    int (&roundChoice)[2][2];
    int (&lastActionType)[2];
    int (&lastActionIndex)[2];
    PreemptiveRight& preemptive_right;
    int (&damage_reduce_flat)[2][4];
    int (&damage_reduce_add)[2][4];
    int (&damage_reduce_mul)[2][4];
    int (&damage_add_extra_mul)[2][4];
    DamageSnapshot& pendingDamage;
    DamageSnapshot& resolvedDamage;
    PinkDamageResolved& resolvedPink;

    //--- 构造函数 ---
    // 未显式播种时复制非对局兼容序列的当前状态（不消费）；显式种子先于开战回调应用。
    BattleContext(IControlBlock* control_block, const SeerRobot robots[],
                  bool pvp_battle = false, std::optional<unsigned int> seed = std::nullopt);
    BattleContext() = delete;
    BattleContext(const BattleContext&) = delete;
    ~BattleContext();

    //--- 基础方法 ---
    void init_battle();

    //--- 状态控制 ---
    bool need_input() const;
    bool at_input_state() const;
    void generateState();
    void back_to_last_state();

    //--- 输入缓冲（FIFO）：多线程下的唯一合法访问口（都持 input_mutex，见成员处锁序）---
    static constexpr std::size_t kInputPacketBytes = 4 * sizeof(int);
    // 往队尾追加一个整包（4 个 int，主机字节序）。调用方写完要负责让 FSM 续跑；
    // FSM 自己只在缓冲区空时等。bytes 版给手里是线格式字节的调用方（Room）。
    void push_input(const int packet[4]);
    void push_input(const char* bytes);
    // 缓冲区里有待解析的输入。
    bool input_pending() const;
    // 取队首一个整包。返回 false = 不足一个整包：残留数据已丢弃，调用方按坏包处理。
    bool pop_input(int out[4]);
    // 丢弃全部待解析输入（弃局 / 终局）。
    void clear_input();
    // 当前排队的整包个数（不足一个整包的残留不计）。
    std::size_t queued_input_packets() const;

    //--- 终局（2026-10-01 死切/终局改造，工单《终局与死切状态机改造单》D1-D5）───
    // 回合上限（0 = 无限）：ROUND_START 入口查 roundCount，到顶 → finish_battle()。
    // 正式对局/场景默认 0；fuzz 由驱动设置（对局必然可终结，不靠决策点上界兜底）。
    int max_rounds = 0;
    // 结束标志位（D5）：死亡漏斗完成即评估终局（某方在场宠死亡已登记且 6 槽无存活
    // → 旗立）。其后亡语/复活 watcher 允许在**当前时点**结算完（与官方"动画计数
    // 跳动"一致），但回合流程各检查点见旗即走 FINISHED，**不因亡语复活回滚终局**。
    bool finish_flag = false;
    // 终局存活数快照（D5 结算口径，2026-10-01）：finish_battle 立旗瞬间按 hp>0
    // 清点。其后亡语复活**不改变本快照**——官方口径"己方压轴击杀对手压轴重生也算
    // 自己赢"（胜负在终局瞬间定档，晚到复活只结算、不改判）。-1 = 未立旗。
    int finish_alive_snapshot[2] = {-1, -1};
    // 胜负结算"视为存活"加账（薇尔诗 4000 黄金万象，effect_des 523：
    // "己方的薇尔诗在胜负结算中视为存活"）：按槽置位，settlement_alive_count 在
    // 快照之上加回"快照时已死但结算视为存活"的槽。由 2513 子句②实现方维护。
    // ⚠️ 口径定稿（2026-10-01 用户游戏口径）：①前提 = 黄金万象**未被消耗**——
    //    持有者登场消耗 token 时清位；②视为存活的宠**不可继续出战**——终局直接
    //    结算，本表只改结算存活数/胜负，不拦终局判定（evaluate_battle_end 不读）。
    //    消逝例外不变：薇本体被消逝则不算存活（档案 §三'）。
    bool settlement_treated_alive[2][6]{};
    // 终局收尾回调：finish_battle() 单次调用（正式对局控制块用它发终局帧；fuzz 计数）。
    std::function<void(BattleContext&)> on_finish;
    // 立旗 + 快照 + 跳 FINISHED + 单次回调。可重入：重复调用只跳转、回调只发一次。
    void finish_battle();
    // 胜负结算口径的存活数（battle_over 汇报与测试共用，2026-10-01 D5）：
    // 基准 = finish_alive_snapshot（未立旗时现场清点 hp>0），再加回
    // settlement_treated_alive 中"已死但结算视为存活"的槽（不重复计活着的）。
    int settlement_alive_count(int side) const;

    //--- Workspace ---
    void resetWorkspace() { ws.reset(); }

    //--- 当前在场异常状态 ---
    void clear_on_stage_abnormal_statuses(int robotId);
    void clear_all_on_stage_abnormal_statuses();
    void set_abnormal_status_end_round(int robotId, int statusId, int endRound);

    //--- 异常回合数冻结（宙变之殢族，2026-09-20 神谕古王线）---
    // frozen[side]=true 时：side 身上所有**生效中**异常的剩余回合数不再减少——
    //   ① tick 回合扣减点对活跃异常 end_round +1（补偿 roundCount 推进，剩余数恒定；
    //      永不到期 → 不发 EVENT_ANOMALY_EXPIRED → 星盘族转不动）；
    //   ② reduce_active_anomaly_rounds（2207 加速消耗）整条短路；
    //   ③ 已到期的异常不复活（冻结只保"还在身上的"）。
    // 由插件按"宙变之殢层数>0"维护（oracle_sync_freeze 助手，见 oracle_runtime.h）。
    bool anomaly_rounds_frozen[2]{};

    void set_anomaly_rounds_frozen(int side, bool frozen) {
        if (side < 0 || side > 1) {
            return;
        }
        anomaly_rounds_frozen[side] = frozen;
    }

    bool is_anomaly_rounds_frozen(int side) const {
        return side >= 0 && side <= 1 && anomaly_rounds_frozen[side];
    }
    void apply_abnormal_status_for_rounds(int robotId, int statusId, int durationRounds);
    int get_abnormal_status_end_round(int robotId, int statusId) const;
    bool has_active_abnormal_status(int robotId, int statusId) const;

    // 该方在场精灵是否**处于任意**异常状态（套装线 2026-09-19 晨曦之星 447 用：
    // "回合开始时若己方在场精灵不处于异常状态则…"）。遍历全部官方异常槽，
    // 任一 end_round 未到期即为真（与 has_active_abnormal_status 同判定式）。
    bool has_any_active_abnormal_status(int robotId) const {
        if (robotId < 0 || robotId > 1) {
            return false;
        }
        for (int statusId = 0; statusId < kOfficialAbnormalStatusSlotCount; ++statusId) {
            if (roundCount < abnormal_status_end_round[robotId][statusId]) {
                return true;
            }
        }
        return false;
    }

    //--- 效果注册 ---
    void registerEffect(State trigger, int owner, std::unique_ptr<ContinuousEffect> effect,
                        EffectContainer container = EffectContainer::Skill);
    // 右值版：省掉 unique_ptr 中间层的一次堆分配（见 TimedBucket::register_effect 注）。
    void registerEffect(State trigger, int owner, ContinuousEffect&& effect,
                        EffectContainer container = EffectContainer::Skill);

    //--- 效果执行 ---
    void execute_registered_actions(int robotId, State state);

    // 回合首时点：执行更新器桶（刷新各魂印节点，once 复位）。由 FSM 在回合边界调用。
    void execute_updater_actions() {
        updater_effects.execute_at(State::BATTLE_ROUND_COMPLETION, 0, this);
        updater_effects.execute_at(State::BATTLE_ROUND_COMPLETION, 1, this);
    }

    //--- 回合结束 ---
    void advanceRound() { ++roundCount; }

    //--- 「无视」凭证授予 API（穿盔/穿透限伤）——由 RuleCenter 承载（PENETRATE_ATTACK/ATTRIBUTE）---
    // category 定作用路径（攻击技能必消耗/属性伤害另一条路），要两条都管就注册两条；counts=次数 rounds=窗口。
    // 为什么不用手写 vector/霍光口径：详: 内核注#grant_penetration。内联实现：插件不链接 sim_core（仿 843 先例）。
    int grant_penetration(int owner, int level, bool ignore_attack_immunity,
                          bool ignore_damage_limit, int counts, int rounds,
                          RuleCategory gate,
                          EffectScope scope = EffectScope::ON_STAGE,
                          int source_effect_id = -1) {
        if (owner < 0 || owner > 1) {
            return -1;
        }
        return rule_center_.grant_penetrate(owner, gate, owner, level, ignore_attack_immunity,
                                            ignore_damage_limit, counts, rounds, roundCount,
                                            scope, source_effect_id,
                                            round_effect_valid_id[owner]);
    }

    // 盔遮蔽标记票（RuleCategory::ARMOR_SUPPRESS，荣光之裁精确化 2026-09-25）：
    // 给 target 一侧挂"可穿盔逐盔遮蔽"标记——condition 是**现场查询**（圣光·格劳瑞：
    // "裁印记>0"，notify 逐盔判定时求值，恒实时）。遮蔽命中时内核按 ARMOR_RESOLVED
    // （blocked=false + 本票 grant_id）发事件，授予方监听匹配后自行扣裁层（事件即
    // 消耗通道）。标记免 tick/免断回合（纯查询票）。返回句柄（授予方 revoke 用）。
    // 内联实现：插件动态库不链接 sim_core，需头文件可见（仿 grant_penetration 先例）。
    int grant_armor_suppress(int source, int target, int source_effect_id,
                             std::function<bool(BattleContext*, int, int, bool)> condition) {
        if (source < 0 || source > 1) {
            return -1;
        }
        return rule_center_.grant_armor_suppress(source, target, source_effect_id,
                                                 std::move(condition));
    }

    // 成功使用攻击技能后统一消费（**攻击门**）：即使对手无阻挡也消费（"下一次攻击"语义），
    // miss/sealed 不消费（调用方保证）。只扣**次数型**；窗口型不扣（RuleCenter 语义）。
    void consume_penetration_grants_after_attack(int owner) {        if (owner < 0 || owner > 1) {
            return;
        }
        rule_center_.consume_penetrate(owner, RuleCategory::PENETRATE_ATTACK, roundCount);
    }

    //--- 次数型攻击伤害增伤（"下N次攻击伤害提升X%"）────────────────
    // 插件可调 inline；伤害结算(stage_simple_attack_damage)对该方累加 pct，攻击后消费。
    void grant_attack_boost(int owner, int source_effect_id, int count, int pct) {
        if (owner < 0 || owner > 1 || count <= 0 || pct <= 0) {
            return;
        }
        attack_boost_grants[owner].push_back(AttackDamageBoost{source_effect_id, count, pct});
        ab_audit(this, 0, owner, attack_boost_grants[owner].size(),
                 attack_boost_grants[owner].data());
    }

    // 成功使用攻击技能后消费：每槽 remaining-1，0 移除（与穿透凭证同步）。
    void consume_attack_boost_grants_after_attack(int owner) {
        if (owner < 0 || owner > 1) {
            return;
        }
        auto& grants = attack_boost_grants[owner];
        ab_audit(this, 1, owner, grants.size(), grants.data());
        for (auto it = grants.begin(); it != grants.end();) {
            --it->remaining;
            if (it->remaining <= 0) {
                it = grants.erase(it);
            } else {
                ++it;
            }
        }
    }

    //--- 技能无效条目授予（内联入口，仿 grant_immunity）---
    // 插件动态库不链接 sim_core（CLAUDE.md 3.9），seal_skill 原语非 inline 调不了——
    // 这是插件挂"盔/威/封属"的唯一入口。统一语义对齐 seal_skill：
    //   source = 挂载（施放）方，target = 被封方；counts/rounds 二选一；
    //   覆盖键 (source_owner, effect_id, category, subtype=kind) 刷新，不追加。
    void grant_skill_invalid(int source, int target, int source_slot, int effect_id,
                             SealKind kind, int counts, int rounds, bool penetrable,
                             EffectScope scope = EffectScope::ON_STAGE) {
        if (source < 0 || source > 1 || target < 0 || target > 1) {
            return;
        }
        // source_valid_id = 来源效果 epoch：封属随授予它的回合类效果被断 → 一并作废。
        rule_center_.grant_seal(source, source_slot, effect_id, target, kind, counts,
                                rounds, penetrable, scope, /*condition=*/nullptr,
                                round_effect_valid_id[source]);
    }

    //--- 药剂反噬（嗑药线，2026-09-22；RuleCenter 承载，**预留位无注册者**）---
    // 查询点只有 SeerRobot::use_medicine：带 HP 回复的药反转为"扣等量体力"。
    // 嗑药不走恢复原语，不受封回血(HEAL_BLOCK)影响——反噬是它唯一的干预通道。
    // @return source_id（revoke_potion_backlash 用；参数非法返回 0）
    int grant_potion_backlash(int source, int source_effect_id, int target,
                              int rounds, EffectScope scope = EffectScope::ON_STAGE) {
        if (source < 0 || source > 1 || target < 0 || target > 1) {
            return 0;
        }
        return rule_center_.grant_potion_backlash(source, source_effect_id, target, rounds,
                                                  roundCount, scope,
                                                  round_effect_valid_id[source]);
    }
    void revoke_potion_backlash(int source_id) {
        if (source_id > 0) {
            rule_center_.revoke(source_id);
        }
    }
    bool has_potion_backlash(int target) const {
        return rule_center_.has_potion_backlash(target, roundCount);
    }

    //--- 伤害抗性有效视图 ---
    // 把 owner 当前在场精灵的**本体**伤害抗性刷进 ws 计算视图（基线重基）。
    // 调用点：sync_workspace_from_on_stage（回合开始 / 换宠）——两者都要，因为 ws 每回合
    // reset 会清视图，而换宠要换成新精灵的本体值。
    //
    // ★ 三层模型（2026-11-22 用户定稿）：base 重基本体（底层，对局只读）；eff =
    //   clamp(base + mid[slot] + top[slot], 0, 100)。mid=魂印赋予层（战螳螂/帝君，
    //   常态参考）、top=临时层（天尊死亡buff）——均 per-slot + 每回合 reset 清零。
    //   三档读取见 battleWorkspace.h 注（常态 eff / 星皇二段 base+mid / SP④ base）。
    void sync_damage_resist_view(int owner) {
        if (owner < 0 || owner > 1) {
            return;
        }
        const ElfPet& pet = seerRobot[owner].elfPets[on_stage[owner]];
        const int slot = on_stage[owner];
        ws.base_resist_pct[owner][0] = pet.damage_resist.crit_pct;
        ws.base_resist_pct[owner][1] = pet.damage_resist.fixed_pct;
        ws.base_resist_pct[owner][2] = pet.damage_resist.percent_pct;
        for (int k = 0; k < 3; ++k) {
            const int merged = ws.base_resist_pct[owner][k]
                + ws.resist_mid_pct[owner][slot][k]
                + ws.resist_top_pct[owner][slot][k];
            const int eff = std::clamp(merged, 0, 100);
            if (k == 0) {
                ws.eff_crit_resist_pct[owner] = eff;
            } else if (k == 1) {
                ws.eff_fixed_resist_pct[owner] = eff;
            } else {
                ws.eff_percent_resist_pct[owner] = eff;
            }
        }
    }

    void sync_damage_resist_view_all() {
        sync_damage_resist_view(0);
        sync_damage_resist_view(1);
    }

    // 抗性修改层（add_resist_boost 的 layer 参）：
    //   SoulMark = 中层·魂印赋予（战螳螂/帝君——常态参考层）
    //   Temp     = 顶层·临时（天尊死亡buff类）
    // 两层语义差 = 星皇之怒二段只忽略顶层（读 base+mid）；SP④两层全穿（读 base）。
    enum class ResistLayer { SoulMark = 0, Temp = 1 };

    // **抗性修改写入**（三层模型，2026-11-22）：效果层的"抗性提高/视为X%"统一走这里
    // ——选层 += pct 后立即重算 eff（clamp 0..100）。per-slot（帝君抗性不跟人走）；
    // 每回合 ws reset 清零 → 提升类效果每回合 ROUND_START 重写（776/32 套路）。
    // kind 位：crit/fixed/percent 三参（与 ws.base_resist_pct 第二维同序）。
    // ⚠️ 替代旧的"直接写 eff_*"路径——直接写会被下一次 sync（换宠）重算冲掉，且无法
    //   被任何无视档（星皇二段/SP④）分离。
    void add_resist_boost(int owner, int slot, ResistLayer layer,
                          int crit, int fixed, int percent) {
        if (owner < 0 || owner > 1 || slot < 0 || slot >= 6) {
            return;
        }
        auto& b = (layer == ResistLayer::SoulMark)
            ? ws.resist_mid_pct[owner][slot] : ws.resist_top_pct[owner][slot];
        b[0] += crit;
        b[1] += fixed;
        b[2] += percent;
        if (slot == on_stage[owner]) {
            sync_damage_resist_view(owner);   // 在场即重算 eff
        }
    }

    //--- 效果注册（插件内联入口）---
    // 插件动态库（moves_lib / soul_lib）不链接 sim_core，只能调头文件内联方法。
    // 这两个入口是插件注册效果的唯一途径——valid_id 绑定、同源去重、回合计数回滚
    // 都由 TimedBucket::register_effect 内部完成。
    // （此前插件是自己手抄这套逻辑：见 resources/moves_lib/lib_1.cpp effect_skill_843 的历史版本。）
    //--- 回合数窗口起算（"N回合内"InRounds vs "下N回合"NextRounds，官方通用规则，用户 2026-09-13 定）---
    // InRounds 后出手顺延（N==1 例外不顺延）；NextRounds 先后手都从下回合起算。
    // 生效区间表/数据来源/用法：详: 内核注#round_effect_start_round
    int round_effect_start_round(int owner, int duration_rounds,
                                 EffectWindowKind window = EffectWindowKind::InRounds) const {
        if (window == EffectWindowKind::NextRounds) {
            return roundCount + 1;   // "下N回合"：先/后出手都从下回合起算
        }
        // "N回合内"：后出手顺延一回合（N>=2 才有"少结算一次"的问题；N==1 是本回合效果）
        if (duration_rounds >= 2 && owner >= 0 && owner <= 1 && is_second_mover(owner)) {
            return roundCount + 1;
        }
        return roundCount;
    }

    // 本回合该 owner 是否后出手（先手权由 MOVE_RIGHT 时点结算并写入 ws.preemptive_right）。
    bool is_second_mover(int owner) const {
        if (owner < 0 || owner > 1) {
            return false;
        }
        switch (ws.preemptive_right) {
            case PreemptiveRight::SEER_ROBOT_1: return owner == 1;
            case PreemptiveRight::SEER_ROBOT_2: return owner == 0;
            default: return false;  // NONE（未结算/双方都没出手）→ 按先出手处理
        }
    }

    // ── 额外行动（通用机制；2026-09-18，官方 effect_des 331/317）────────────────
    // **信号**：本回合该 owner 是否正处于额外行动时点。
    // ★ 刻意**从 currentState 派生**而不是另存一个布尔位：额外行动的时点就是这两个状态
    //   本身，派生值不可能与 FSM 失步；另存标志则"进入置位 / 离开清位"两处都要维护，
    //   任何 early-return 漏清就会把后续的普通行动误判成额外行动（假信号比没信号更难查）。
    // ⚠️ 语义边界：**"处于额外行动时点" ≠ "发生了额外行动"**——"跳过主流程"
    //   （嗑药/换宠/被控/死宠）的跳转同样落在这个状态上，只是桶空跑。
    //   判"真发生了额外行动"读 ws.extra_action_count / ws.extra_action_pending。
    bool in_extra_action(int owner) const {
        if (owner < 0 || owner > 1) {
            return false;
        }
        if (currentState == State::BATTLE_FIRST_EXTRA_ACTION) {
            return !is_second_mover(owner);
        }
        if (currentState == State::BATTLE_SECOND_EXTRA_ACTION) {
            return is_second_mover(owner);
        }
        return false;
    }

    // **声明**一次额外行动（效果侧调用）：置 pending，供 FSM 在额外行动时点消费。
    // 幂等——同回合同一方重复声明只算一次（"同回合多次额外行动"是后续议题，
    // 字段 ws.extra_action_count 已留）。
    void declare_extra_action(int owner) {
        if (owner < 0 || owner > 1) {
            return;
        }
        ws.extra_action_pending[owner] = true;
    }

    // **消费**一次额外行动声明（FSM 调用）：返回 true = 本回合确实声明过，调用方据此
    // 执行额外行动时点桶。一次性——消费即清位并记数，避免一次声明被两个时点各跑一遍
    // （同一回合里先手方的 FIRST_EXTRA_ACTION 与后手方的 SECOND_EXTRA_ACTION 都会问）。
    bool consume_extra_action_declaration(int owner) {
        if (owner < 0 || owner > 1 || !ws.extra_action_pending[owner]) {
            return false;
        }
        ws.extra_action_pending[owner] = false;
        ++ws.extra_action_count[owner];
        return true;
    }

    // 无法行动（effect 39 族）：置"当回合无法行动"并**撤掉**该方未消费的额外行动
    // 声明（否则声明残留到下回合会在错误的回合引爆）。插件经 CoreApi 或直接调用。
    void suppress_extra_action(int owner) {
        if (owner < 0 || owner > 1) {
            return;
        }
        cannot_act_round[owner] = true;
        ws.extra_action_pending[owner] = false;
    }

    //--- 消耗全部体力印记（死亡印记）---
    // 挂载（幂等：同挂印者-同目标已有印记则不重复）。插件经 CoreApi 调用。
    void attach_hp_consume_mark(int marker_side, int marker_slot,
                                int target_side, int target_slot);
    // 目标切走/真死时清印记（perform_switch / defeat_pet 调）。
    void clear_hp_consume_marks(int side, int slot);
    // 挂印者下场时清其挂出的全部印记（perform_switch 调——"挂印者切走即失效"，
    // 用户 2026-09-23 口径；表条目不残留，防其再上场重挂时被幂等分支挡住不结算）。
    void clear_hp_consume_marks_attached_by(int side, int slot);
    // 回合结算：挂印者行动结束（AFTER_ACTION_END，被动桶节点）调——
    // 目标体力清 0 → defeat_pet(HP_CONSUME)；每条印记每回合只结一次。
    void settle_hp_consume_marks(int marker_side);

    void register_skill_effect(State trigger, int owner, std::unique_ptr<ContinuousEffect> effect) {
        if (owner < 0 || owner > 1) {
            return;
        }
        skills_effects.register_effect(trigger, owner, std::move(effect), round_effect_valid_id[owner]);
    }
    void register_skill_effect(State trigger, int owner, ContinuousEffect&& effect) {
        skills_effects.register_effect(trigger, owner, std::move(effect), round_effect_valid_id[owner]);
    }

    void register_soulmark_effect(State trigger, int owner, std::unique_ptr<ContinuousEffect> effect) {
        if (owner < 0 || owner > 1) {
            return;
        }
        soul_mark_effects.register_effect(trigger, owner, std::move(effect), round_effect_valid_id[owner]);
    }
    void register_soulmark_effect(State trigger, int owner, ContinuousEffect&& effect) {
        soul_mark_effects.register_effect(trigger, owner, std::move(effect), round_effect_valid_id[owner]);
    }

    void register_suit_effect(State trigger, int owner, std::unique_ptr<ContinuousEffect> effect) {
        if (owner < 0 || owner > 1) {
            return;
        }
        suit_effects.register_effect(trigger, owner, std::move(effect), round_effect_valid_id[owner]);
    }
    void register_suit_effect(State trigger, int owner, ContinuousEffect&& effect) {
        suit_effects.register_effect(trigger, owner, std::move(effect), round_effect_valid_id[owner]);
    }

    //--- 套装激活（套装线，2026-09-19）---
    // 把双方 active_suits 的套装程序注册进套装桶（TEAM 常驻）。
    // ⚠️ 内核合并前由场景测试在 start() 前手动调用（模拟内核自动执行）；等内核侧
    //    "游戏开始前加载并跑一遍"落地后改为 init_battle 内自动调用（见台账）。
    // 实现（Suit 类 + 程序展开）在 entities/suit.h / src/entities/suit.cpp——
    // 需要 SuitManager 完整类型，battleContext.h 不能反向包含它。
    void activate_suits();

    // 穿戴清单 → 激活套装 + 数值加成累计（构造时调用；side=0/1）。
    // 实现同上在 src/entities/suit.cpp（要查 equip/suit/custom_equip_stats 表）。
    void resolve_equipment(int side);

    //--- 切换/清场 ---
    // 使某方所有 ON_STAGE 效果惰性失效（切换精灵/清场用）。
    // 通过递增版本号实现：旧 ON_STAGE 效果 valid_id_ 不匹配 → 执行时跳过 + cleanup 移除。
    // TEAM 效果不受影响（scope_ == TEAM 不检查 valid_id_）。
    // 切换同时递增监听器版本号 → 该方 ON_STAGE 监听器（含被断补偿）一并作废，
    // 不继承给下一个登场精灵。
    void invalidate_on_stage_effects(int owner) {
        ++round_effect_valid_id[owner];
        ++watcher_valid_id[owner];
        lethal_damage_hooks_[owner].clear();
        ++pipeline_valid_id[owner];   // 两条伤害管线的 ON_STAGE 条目一并作废（TEAM 保留）
        // ON_STAGE 回合效果已全部失效，清各桶计数器（epoch 递增后它们都会被 cleanup 移除）
        skills_effects.reset_round_count(owner);
        soul_mark_effects.reset_round_count(owner);
        death_cleanup_effects.reset_round_count(owner);
        // 次数型穿透授予不继承给新精灵：改由 RuleCenter 承载，ON_STAGE 条目在上面
        // 的 `rule_center_.clear_on_stage(owner, ...)` 里一并清掉。
        attack_boost_grants[owner].clear();  // 次数型攻击增伤不继承给新精灵
        force_execute_on_pp0[owner] = false;  // 魂印条件信号不继承给新精灵（待新魂印重新激活）
        ignore_pp[owner] = false;
        pp_reverse[owner] = false;
        pending_skill_replacement[owner] = SkillReplaceSource{};  // 米修莉式转换不继承（"下场不保留"）
        // 统一规则容器：清掉**下场精灵**（当前 on_stage）挂载的 ON_STAGE 条目
        // （免疫源 + 盔/威/封属 + ③层命中失效一起）；TEAM 绑定保留（队伍被动，切换不丢）。
        // ⚠️ 生命周期锚 source：封属/命中失效挂**施放方**，故清的是施放方换宠名下的；
        //    免疫挂被护方自身(source==target)。on_stage 尚未更新 → 正是下场槽。
        rule_center_.clear_on_stage(owner, on_stage[owner]);
        // 事件中心：把刚被 `++watcher_valid_id` 作废的 ON_STAGE 监听器**当场摘掉**。
        // ⚠️ 只递增版本号是**惰性**的（drain 会跳过、cleanup 会移除），但真正的移除发生在
        //    回合扣减点 `cleanup_expired_effects` —— 中间隔着大半回合，期间这些死条目
        //    还挂在表里。换宠是"强力清除源"，就地清干净（用户 2026-09-15 发现的漏）。
        event_center_.cleanup(roundCount, watcher_valid_id);
        // 注：伤害抗性本体在 pet 上（跨切换保留），不在此清；ws 有效视图由
        //     调用方的 sync_workspace_from_on_stage → sync_damage_resist_view 从新精灵重基。
        pink_reduce_pct[owner] = 0;
        heal_mod_pct[owner] = 0;             // 恢复效果修正不继承
        anomaly_conversion[owner].clear();   // 异常转化规则不继承（镜像：弹控已并入 RuleCenter REFLECT，随切回清）
        elf_element_view_bound_slot[owner] = -1;  // 新精灵下次 sync 重基系别
    }

    //--- 清空效果 ---
    void clearAllEffects() {
        skills_effects.clear();
        soul_mark_effects.clear();
        suit_effects.clear();   // 套装条目随对局清；下一局由 activate_suits 重新激活
        passive_effects.clear();   // 被动桶（第四容器）随对局清——死亡印记结算节点不跨局残留
        updater_effects.clear();
        death_cleanup_effects.clear();
        rule_center_.clear_all();  // 免疫 + 盔/威/封属 + ③层命中失效 一次清
        // 穿透授予改由 RuleCenter 承载（rule_center_.clear_all() 上面已清）。
        attack_boost_grants[0].clear();
        attack_boost_grants[1].clear();
        force_execute_on_pp0[0] = false;
        force_execute_on_pp0[1] = false;
        ignore_pp[0] = false;
        ignore_pp[1] = false;
        pp_reverse[0] = false;
        pp_reverse[1] = false;
        pink_reduce_pct[0] = pink_reduce_pct[1] = 0;
        heal_mod_pct[0] = heal_mod_pct[1] = 0;
        anomaly_conversion[0].clear();
        anomaly_conversion[1].clear();
        block_offstage_to_onstage = false;   // 场下源抑制场域（2513）战斗结束清
        for (int side = 0; side < 2; ++side) {
            for (int slot = 0; slot < 6; ++slot) {
                reset_pet_defeat(side, slot);
            }
        }
        death_interceptors.clear();          // 死亡拦截器（免死/真2命）随对局清
        for (auto& hooks : lethal_damage_hooks_) hooks.clear();
        extra_spirits[0].clear();            // 额外精灵容器随对局清（黑白龙/咽咎尸骸…）
        extra_spirits[1].clear();
        hp_consume_marks.clear();            // 消耗全部体力印记（死亡印记）随对局清（连续对局复用 context 防泄漏）
        anomaly_view_layers.clear();         // K6 虚拟异常视图层数随对局清
        for (int side = 0; side < 2; ++side) {
            for (int slot = 0; slot < 6; ++slot) {
                last_damage_actor[side][slot] = -1;   // 死亡归因不跨对局残留
                last_landed_hit[side][slot] = {};     // 落血记录不跨对局残留
            }
        }
        pending_skill_replacement[0] = SkillReplaceSource{};
        pending_skill_replacement[1] = SkillReplaceSource{};
        elf_element_view_bound_slot[0] = elf_element_view_bound_slot[1] = -1;
        for (int p = 0; p < 2; ++p) {
            for (ElfPet& pet : seerRobot[p].elfPets) {
                pet.soulmark_storage.clear();   // 下场保留槽：战斗结束/清场清空
                pet.on_stage_storage.clear();   // 本次上场槽：同上（换宠另有 perform_switch 单独清）
            }
        }
        event_center_.clear_all();
        rule_center_.clear_all();
        damage_pipeline_.clear();
        install_default_damage_reduction();
        install_default_damage_block();
        install_default_damage_amp();
        install_default_damage_amp_extra();
        install_default_damage_guard_detect();
        install_default_damage_floor();
        pink_damage_pipeline_.clear();
        install_default_pink_mitigation();
        // ⚠️ 同 init_battle：本函数也注册粉伤条目，必须在粉伤 clear 之后。
        install_default_abnormal_mods();   // 异常状态自带的增/减伤与增粉（2026-09-18）
        trait_state_[0].clear();
        trait_state_[1].clear();
        // 能力等级本体（on-stage 作用域）：新对局必须清零——否则复用同一批 pet 对象的场景
        // （训练模式/连续对局）会把上一局的强化带进来。
        clear_ability_levels(0);
        clear_ability_levels(1);
        hp_zero_converted[0] = hp_zero_converted[1] = false;
        skill_use_seq[0] = skill_use_seq[1] = 0;
        anomaly_duration_cap[0] = anomaly_duration_cap[1] = 0;   // 异常持续上限随对局清（476 套装线）
        plugin_storage.clear();
        effect_arg_faults.clear();   // 解包错误登记随局清；粘性标志一并复位
        effect_arg_faulted = false;
        effect_arg_reported_ = 0;
        effect_arg_faults_suppressed = 0;
        invalid_skill_damage_hooks.clear();
        sync_on_stage_trait(0);
        sync_on_stage_trait(1);
        install_common_trait_effects(this);
    }

    //--- 回合类效果管理 ---

    /**
     * 清理所有已过期的回合类效果
     *
     * 在 BATTLE_ROUND_REDUCTION_ALL_ROUND_MINUS 统一调用，
     * 遍历两个时点桶，移除 isExpired() == true 或被 epoch 作废的效果。
     * 各桶内部同时更新自己的回合计数。
     */
    void cleanup_expired_effects();

    /**
     * 机械无效化目标全部回合类效果（内核操作，O(1)）。
     *
     * 递增 round_effect_valid_id[robotId] 使所有旧效果失效并归零计数器。
     * 免疫检查、结果判定、EVENT_BREAK 事件由原语 break_round_effects
     * （include/primitives/battle_primitives.h）负责。
     * 注意：Mark ID 0（异常免疫标记）不受断回合影响，它不在效果桶中。
     *
     * 内联实现：插件动态库不链接 sim_core，需头文件可见（仿 843 / grant_penetration 先例）。
     */
    void invalidate_all_round_effects(int robotId) {
        if (robotId < 0 || robotId > 1) {
            return;
        }
        // 断回合 = 消"回合类效果"。epoch 递增保留：回合类条目照常作废，规则中心
        // 票（攻击无效等，场景 109 C2 口径）照常清。但常驻魂印（duration=-1，STAGE
        // 作用域）不属于回合类 —— 旧实现一刀切会把圣灵谱尼七刻印等常驻 STAGE 魂印
        // 误杀（神圣复苏消双方回合类效果后，生命/能量/轮回刻当场哑火，2026-09-22
        // 用户实测）。这里 bump 后把常驻条目的 epoch 刷新，使它们在作废浪潮中幸存；
        // 切换/清场（invalidate_on_stage_effects）不刷新，常驻魂印照常随下场作废。
        ++round_effect_valid_id[robotId];
        skills_effects.refresh_permanent_epoch(robotId, round_effect_valid_id[robotId]);
        soul_mark_effects.refresh_permanent_epoch(robotId, round_effect_valid_id[robotId]);
        death_cleanup_effects.refresh_permanent_epoch(robotId, round_effect_valid_id[robotId]);
        suit_effects.refresh_permanent_epoch(robotId, round_effect_valid_id[robotId]);
        // 被动桶同样纳入保命：死亡印记结算节点等常驻被动条目是非回合类，断回合
        // 不杀（切换路径 invalidate_on_stage_effects 不刷新 → 挂印者下场照常作废）。
        passive_effects.refresh_permanent_epoch(robotId, round_effect_valid_id[robotId]);
        skills_effects.reset_round_count(robotId);
        soul_mark_effects.reset_round_count(robotId);
        death_cleanup_effects.reset_round_count(robotId);
        // Q2：来源 ON_STAGE 效果被断作废 → 其授予的非免疫规则一并作废（免疫豁免）。
        rule_center_.invalidate_stale(robotId, round_effect_valid_id[robotId]);
    }

    /**
     * 注册被断回合补偿回调 —— 事件通道兼容层
     *
     * 等价于向事件中心注册一个监听 EVENT_BREAK 的 watcher：
     * - 只在"自己（owner）被断"（event.target == owner）时触发；
     * - once 语义：触发一次后自动移除（与被断补偿只触发一次一致）；
     * - 窗口 = duration_rounds，与关联回合效果一致。
     *
     * @param owner           注册方（被断回合时的补偿触发方）
     * @param duration_rounds 持续回合（0 = 永久）
     * @param fn              补偿逻辑
     * @return watcher_id    用于 remove_break_callback 手动注销
     */
    int register_break_callback(int owner, int duration_rounds,
                                std::function<void(BattleContext*)> fn);

    /**
     * 手动注销被断回合补偿回调
     */
    void remove_break_callback(int owner, int callback_id);

    //--- 免疫内核便利方法 ---

    /**
     * 授予免疫。coverage 用 state_coverage_bit / coverage_all / coverage_union 构造。
     * @param source_id 0 = 按覆盖键授予；1..(2^30-1) = 本侧固定别名；更高的正数 = 引擎返回的免疫句柄（快照 re-grant）
     * @param tier 免疫层级（ImmunityTier）：Ancient=古代层（官方"带补丁"老免控，两种施加都挡，
     *             如 effect 48）；Modern=现代层（默认，只挡现代施加）。古早施加原语只查 Ancient。
     * @return source_id（revoke 用）
     */
    int grant_immunity(int owner, ImmunityType type, uint64_t coverage,
                       uint64_t anomaly_mask = 0, int duration_rounds = 0, int source_id = 0,
                       bool soul_immunity = false,
                       EffectScope scope = EffectScope::ON_STAGE,
                       int counts = 0, int source_effect_id = -1,
                       ImmunityTier tier = ImmunityTier::Modern,
                       std::function<bool(const BattleContext*, int)> condition = nullptr,
                       ImmunityRoll roll = nullptr) {
        // 免疫单对象：source==target==被护方 owner。转发 RuleCenter（覆盖键含 subtype=type，
        // 免异常+免弱不同 type 各占一条）。
        // counts>0 = 次数型（"免疫下N次某威胁"）：查询命中后由 consume_immune 扣一次，扣到 0 注销。
        // source_effect_id：覆盖键的来源维度。默认 -1（匿名）→ 同类型免疫互相覆盖；
        //   需要"窗口类免控 + 次数型次免"并存时，各传自己的 effect_id 才各占一条。
        // condition 为只读条件；roll 只在原语实际结算时用传入的对局 RNG。
        return rule_center_.grant_immune(owner, static_cast<int>(type), coverage, anomaly_mask,
                                         duration_rounds, roundCount, source_id, soul_immunity,
                                         scope, /*source_slot=*/-1, counts, source_effect_id,
                                         static_cast<int>(tier), std::move(condition), std::move(roll));
    }

    void revoke_immunity(int owner, int source_id) {
        rule_center_.revoke_immunity(owner, source_id);
    }

    // ── 概率闸门（亮节族；2026-09-22）────────────────────────────────────
    /**
     * 授予概率闸门：把**施加方申报的概率**按 threshold/below/above 改写成另一档。
     * 见 RuleCenter::RuleCategory::CHANCE_GATE 注（纯查询、不消费、窗口用 rounds 表达）。
     * @param owner        闸门**持有方**（被保护方；护的是自己）
     * @param source_effect_id 覆盖键的来源维度（同一效果重复授予是刷新，不是追加）
     * @param below_result / above_result  改写成什么；**负数 = 该档不改写**
     * @param source_mask  ChanceSource 位掩码，管辖哪些来源（亮节 = kChanceSourceAll）
     * @param rounds       窗口回合数（0 = 不过期，由授予方 revoke）
     * @return source_id（revoke 用）
     */
    int grant_chance_gate(int owner, int source_effect_id, ChanceTag tag, int threshold_pct,
                          int below_result, int above_result, uint32_t source_mask, int rounds,
                          EffectScope scope = EffectScope::ON_STAGE) {
        return rule_center_.grant_chance_gate(owner, source_effect_id, tag, threshold_pct,
                                              below_result, above_result, source_mask, rounds,
                                              roundCount, scope);
    }

    /**
     * 概率裁定（**掷骰之前**调用）：把申报概率交给闸门改写后返回。
     * pct<0 = 未申报 → 原样返回；<=0 必定不触发；>=100 必定触发；其余由调用方掷一次 rand。
     * 掷点留在调用方还是原语里都可以——**两边共用这一道闸门**，语义不分叉
     * （原语入口 `chance_pct` 参数见 apply_anomaly 家族）。
     */
    int rewrite_anomaly_chance(int protected_side, int actor, int pct, ChanceSource source,
                               ChanceTag tag = ChanceTag::AnomalyAttach) const {
        return rule_center_.rewrite_anomaly_chance(protected_side, actor, pct, tag, source,
                                                  roundCount);
    }

    /**
     * is_immune - 原语在动作前查询"目标在此时点是否免疫该威胁"。
     * @param status_id ANOMALY 类型专用：被查询的异常状态 id；其余类型忽略
     */
    bool is_immune(int owner, ImmunityType type, State timing, int status_id = 0) const {
        return rule_center_.is_immune(owner, static_cast<int>(type), state_coverage_bit(timing),
                                      roundCount, status_id, /*soul_filter=*/-1, /*tier_filter=*/-1,
                                      this);
    }

    // 强封回血不看时点或加疗。实际恢复入口传自己的目标槽；体力重置不走本查询。
    bool is_heal_blocked_all(int side, int slot) const {
        return rule_center_.is_heal_blocked_all(side, slot, roundCount);
    }

    // 细分查询：次免/回合类免疫（soul=false）先于抗性判定；魂免（soul=true）在抗性失败后才查。
    // tier_filter：-1=不限层级（现代施加：两种免疫都响应）；Ancient=只查古代层条目
    // （古早施加原语专用——现代免疫/弹控对主动毒不可见）。
    bool is_immune_effect(int owner, ImmunityType type, State timing, int status_id = 0,
                          int tier_filter = -1) const {
        return rule_center_.is_immune(owner, static_cast<int>(type), state_coverage_bit(timing),
                                      roundCount, status_id, /*soul_filter=*/0, tier_filter,
                                      this);
    }
    bool is_immune_soul(int owner, ImmunityType type, State timing, int status_id = 0,
                        int tier_filter = -1) const {
        return rule_center_.is_immune(owner, static_cast<int>(type), state_coverage_bit(timing),
                                      roundCount, status_id, /*soul_filter=*/1, tier_filter,
                                      this);
    }

    // 处理已发生的威胁；允许概率票掷点，但此入口不扣次数。
    bool resolve_immunity(int owner, ImmunityType type, State timing, int status_id = 0,
                          int soul_filter = -1, int tier_filter = -1) {
        return rule_center_.is_immune(owner, static_cast<int>(type), state_coverage_bit(timing),
                                      roundCount, status_id, soul_filter, tier_filter, this, this);
    }

    /**
     * consume_immune - 查询并**消费**次数型免疫（"免下N次"）。
     * 与 is_immune（纯查询）配对；窗口/永久免疫（counts==0）不扣。
     * 异常施加用 resolve_anomaly_protection 一次结算免疫、扣次和回弹，避免重复求值。
     */
    bool consume_immune(int owner, ImmunityType type, State timing, int status_id = 0,
                        int soul_filter = -1, int tier_filter = -1) {
        const bool consume_all = (type == ImmunityType::ANOMALY);
        return rule_center_.consume_immune(owner, static_cast<int>(type),
                                           state_coverage_bit(timing), roundCount,
                                           status_id, soul_filter, tier_filter, this, consume_all, this);
    }

    //--- 伤害管线便利方法 ---

    /**
     * 注册一个伤害修正效果到指定阶段。
     * fn 通过 ctx->resolvedDamage 读取/修改当前伤害值（resolvedDamage.final）。
     * 被抑制的类别（所属方 damage_suppress_mask）在 walk 时自动跳过。
     *
     * P2：模板透传**裸可调用体**（不预装箱 std::function）——无捕获 lambda 在管线侧
     * 经 is_convertible 探测转为裸函数指针进描述符（装箱后 target<函数指针> 恒空，
     * 见 damage_pipeline.h 头注）；带捕获的走堆盒后备。注册语义与 P2 前逐位一致。
     */
    template <class Fn>
    void register_damage_effect(DamagePhase phase, int owner, DamageEffectCategory category,
                                Fn&& fn,
                                EffectScope scope = EffectScope::ON_STAGE,
                                BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        if (owner < 0 || owner > 1) return;
        damage_pipeline_.register_effect(phase, owner, category, std::forward<Fn>(fn),
                                         pipeline_valid_id[owner], scope == EffectScope::TEAM, copy);
    }

    //--- 粉伤管线便利方法 ---

    /**
     * 注册一个粉伤结算效果到指定阶段。
     * fn 通过 ctx->resolvedPink 读取/修改当前结算值（resolvedPink.final）。
     *
     * ⚠️ owner 桶语义：增粉（AMP）挂**来源方**桶，其余（抗性/免减/上限/护罩）挂**承受方**桶。
     *    需要用到的那一侧与 `resolvedPink.target/actor` 不符时回调里直接早退（默认回调就是这么写的）。
     * ⚠️ 与红伤不同，本管线**不消费 damage_suppress_mask**（粉伤侧无抑制口径，见头文件）。
     */
    template <class Fn>
    void register_pink_damage_effect(PinkDamagePhase phase, int owner,
                                     Fn&& fn,
                                     EffectScope scope = EffectScope::ON_STAGE,
                                     BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        if (owner < 0 || owner > 1) return;
        pink_damage_pipeline_.register_effect(phase, owner, std::forward<Fn>(fn),
                                              pipeline_valid_id[owner], scope == EffectScope::TEAM, copy);
    }

    //--- 通用特性运行时层（内联入口，插件可调；仿 grant_immunity 先例）---
    // 登场特性槽：init_battle / perform_switch 时从 pet.commonTrait 拷入 trait_state_[side].own，
    // 行为函数与查询入口读槽（不再惰性读 pet 数据）；全队扫描类检测（咤克斯/琉梦数层）
    // 直接逐宠读 pet.commonTrait + trait_kind_from_name（pet 数据，不入槽）。

    /**
     * 把当前登场精灵的通用特性拷进 context 槽（trait_state_[side].own）。
     * init_battle（首发登场）与 perform_switch（主动切换/死亡换宠的共同漏斗）调用。
     */
    void sync_on_stage_trait(int side) {
        if (side < 0 || side > 1) {
            return;
        }
        const ElfPet& pet = seerRobot[side].elfPets[on_stage[side]];
        trait_state_[side].own = effective_trait_from_common(pet.commonTrait);
    }

    /**
     * 查询某方某类特性当前是否被抑制（扎克斯式条目，惰性判活：来源方登场槽 + epoch）。
     * ⚠️ 瞬杀的特殊性：被抑制 ≠ 不触发——瞬杀照常掷点、照常调秒杀原语，
     *    抑制表现为**原语短路**（不归零）。该查询由原语调用（见 battle_primitives.h）。
     */
    bool is_trait_suppressed(int side, TraitKind kind) const {
        if (side < 0 || side > 1) {
            return false;
        }
        for (const TraitSuppression& s : trait_state_[side].suppressions) {
            if (s.kind != kind) {
                continue;
            }
            if (s.source_valid_id != 0 && s.source_valid_id != round_effect_valid_id[s.source_owner]) {
                continue;   // 来源效果已被断回合作废
            }
            if (s.source_slot >= 0 && s.source_owner >= 0 && on_stage[s.source_owner] != s.source_slot) {
                continue;   // 来源方已换宠（抑制是登场精灵的被动）
            }
            return true;
        }
        return false;
    }

    /**
     * 查询某方当前**生效**的通用特性。
     * @param kind 指定机制（None = 任意第一个生效特性，检查类效果用）。
     * @param include_suppressed true = 被抑制的也返回（瞬杀钩位用：抑制≠不触发，触发后
     *        由秒杀原语短路；默认 false = 跳过被抑制的）。
     * @return 解析结果；该方没有（或被抑制且未要求包含）时 nullopt。
     * 解析优先级：登场特性槽（trait_state_[side].own）→ 复制条目（同 kind 时本体优先，
     * 不做叠加——一个精灵至多一个本体特性，复制来的同 kind 视为同一份）。
     */
    std::optional<EffectiveTrait> effective_common_trait(int side, TraitKind kind = TraitKind::None,
                                                         bool include_suppressed = false) const {
        if (side < 0 || side > 1) {
            return std::nullopt;
        }
        const EffectiveTrait& own = trait_state_[side].own;
        if (own.kind != TraitKind::None
            && (kind == TraitKind::None || own.kind == kind)
            && (include_suppressed || !is_trait_suppressed(side, own.kind))) {
            return own;
        }
        for (const TraitOverlay& e : trait_state_[side].copies) {
            if (kind != TraitKind::None && e.trait.kind != kind) {
                continue;
            }
            if (!include_suppressed && is_trait_suppressed(side, e.trait.kind)) {
                continue;
            }
            if (e.source_valid_id != 0 && e.source_valid_id != round_effect_valid_id[e.source_owner]) {
                continue;
            }
            if (e.source_slot >= 0 && e.source_owner >= 0 && on_stage[e.source_owner] != e.source_slot) {
                continue;
            }
            return e.trait;
        }
        return std::nullopt;
    }

    /**
     * 抑制某方的某类通用特性（扎克斯式"抑制对手的瞬杀"）。
     * @param source_owner   谁抑制的（生命周期锚）
     * @param source_valid_id 授予时的 round_effect_valid_id[source_owner]（0 = 不参与断回合作废）
     * @param source_slot    授予时来源方登场槽（-1 = 不锚槽位；≥0 则来源方换宠即失效）
     */
    void suppress_common_trait(int target_side, TraitKind kind, int source_owner,
                               int source_valid_id = 0, int source_slot = -1) {
        if (target_side < 0 || target_side > 1) {
            return;
        }
        trait_state_[target_side].suppressions.push_back(
            TraitSuppression{kind, source_owner, source_slot, source_valid_id});
    }

    /**
     * 复制一条生效特性到 dest_side（妙时天女式）。
     * 「取消触发条件」的复制升级 = 置 proc_forced（概率触发 → 必发，行为函数统一消费）。
     * 条目生命周期锚来源方（source_valid_id/source_slot 语义同 suppress_common_trait）。
     */
    void copy_common_trait(int dest_side, const EffectiveTrait& trait,
                           int source_owner, int source_valid_id = 0, int source_slot = -1) {
        if (dest_side < 0 || dest_side > 1) {
            return;
        }
        TraitOverlay e;
        e.trait = trait;
        e.trait.copied = true;
        e.source_owner = source_owner;
        e.source_slot = source_slot;
        e.source_valid_id = source_valid_id;
        trait_state_[dest_side].copies.push_back(e);
    }

    //--- 引擎默认回调（常驻，TEAM 绑定：**不受切换作废**）---
    // ⚠️ 默认回调必须走 TEAM：它们只装一次（init_battle / clearAllEffects），
    //    若是 ON_STAGE，第一次换宠就会把整条减免链作废掉（这是最容易踩的坑）。
    template <typename Fn>
    void register_default_damage_effect(DamagePhase phase, int owner,
                                        DamageEffectCategory category, Fn&& fn,
                                        BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        register_damage_effect(phase, owner, category, std::forward<Fn>(fn),
                               EffectScope::TEAM, copy);
    }
    template <typename Fn>
    void register_default_pink_effect(PinkDamagePhase phase, int owner, Fn&& fn,
                                      BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        register_pink_damage_effect(phase, owner, std::forward<Fn>(fn), EffectScope::TEAM, copy);
    }

    /**
     * 安装默认粉伤免减（**三个阶段**：RESIST + REDUCE_EXTRA + HOOD），全部只对**承受方**桶生效。
     *
     *   ① `RESIST`：免疫粉伤 → 该来源抗性%（固定走 `eff_fixed_resist_pct`、百分比走
     *      `eff_percent_resist_pct` 有效视图，可被临时 buff 改）。取整按官方 `伤害量−伤害量×抗性`
     *      （乘法向下取整，L84）。
     *   ② `REDUCE_EXTRA`：**特效免减**（`pink_reduce_pct`），乘法、排在抗性之后（L463 的乘算链）。
     *   ③ `HOOD`：护罩吸收 —— **最后一步**（算完所有免减再扣护罩），记 `absorbed` 并发破罩事件。
     *      ⚠️ 扣体力**不在这里**：管线只是把值定形，扣血由 `deal_damage` 在管线之后统一做，
     *        这样"体力有没有真降"才有唯一判据（免粉补偿一族靠它）。
     *
     * 每次粉伤结算前确保已安装（init_battle / clearAllEffects 后调用）。
     */
    void install_default_pink_mitigation();

    /**
     * 安装默认减伤（**两个阶段**：REDUCE_FLAT + REDUCE_PCT，均 MITIGATE 类别）。
     *
     * 官方减伤区固定顺序（L402）：「**点数减伤——百分比减伤——伤害锁定——伤害免疫**」→
     * ① `REDUCE_FLAT` 读 `damage_reduce_flat`（点数，求和后从 final 扣，不为负）；
     * ② `REDUCE_PCT` 读 `damage_reduce_add/mul`（加算求和钳 100 + 乘算连乘；
     *    2026-09-20 口径：叠加超 100% 修正为 100%——红伤归零，不是整段减伤失效）。
     * 两者分开是因为顺序可观测：(base-30)×0.5 ≠ base×0.5-30。
     *
     * MITIGATE 类别 → 可被 damage_suppress_mask 抑制（如沧岚"挡伤失效"）。
     * 每次攻击伤害结算前确保已安装（init_battle / clearAllEffects 后调用）。
     */
    void install_default_damage_reduction();

    /**
     * 安装默认**链首受击快照**（GUARD_DETECT 阶段，DETECT 类别）。
     * 把该阶段（伤害链**第一位**、增伤之前）的伤害值记进 `ws.guard_detect_damage[defender]`，
     * 供「受高伤/受低伤」一族魂印读取（不灭地威·萨瑞卡 1217）。
     *
     * ⚠️ 必须由**管线**写而不是插件自己在攻击时点的桶里读：那些时点的桶只跑当回合 mover 一侧，
     *    防守方魂印在自己不是 mover 时根本不执行。管线是双方都走的。
     * DETECT 类别 → 吃 `damage_suppress_mask`（挡伤失效同样废掉受高伤检测）。
     * 每次攻击伤害结算前确保已安装（init_battle / clearAllEffects 后调用）。
     */
    void install_default_damage_guard_detect();

    /**
     * 安装默认**保底伤害**（FLOOR 阶段，AMP 类别）。
     * "造成的伤害不少于{0}"（effect 447 族）：把经过增伤/减伤区后的红伤抬到至少
     * `ws.damage_floor[attackerId]`（攻击技能效果体在 SKILL_EFFECT 时点写入）。
     * 官方时点链 L345 保底在减伤区之后、锁伤之前；挡伤/免伤（BLOCK）在它之后仍能归零。
     * 每次攻击伤害结算前确保已安装（init_battle / clearAllEffects 后调用）。
     */
    void install_default_damage_floor();

    /**
     * 安装默认**非通用增伤**（AMP_EXTRA 阶段，AMP 类别，**乘法**）。
     * 官方 L352：「通用增伤……所有的通用增伤**加法**计算，而非通用增伤全部**乘法**计算」；
     * 措辞判据是"**额外**提升X%"（693 圣光吟诵）。
     *
     * ⚠️ 为什么单开一个阶段而不是并进 AMP：阶段序就是机制——AMP_EXTRA 排在 AMP 之后、
     *   而犀牛的受高伤检测（GUARD_DETECT）在链首 → **"693 增伤乱穿犀牛"**（L348）由此成立。
     * AMP 类别 → 不被 damage_suppress_mask 抑制（增伤不是"挡伤"）。
     * 每次攻击伤害结算前确保已安装（init_battle / clearAllEffects 后调用）。
     */
    void install_default_damage_amp_extra();

    /**
     * 安装**异常状态自带的**伤害/回复修正（常驻、TEAM 绑定、换宠不作废）。
     *
     * 覆盖（官方 effect_des kind=2 逐条文本）：狂暴(14) 攻击伤害翻倍、星赐(33) 攻击伤害+30%、
     * 虚弱诅咒(26) 攻击伤害额外-50%、致命诅咒(25) 受到攻击伤害额外+50%、
     * 衰弱(11) 按回合数受到攻击伤害额外 +25%~500%、山神守护(12) 对手受到攻击伤害-80%、
     * 星哲(34) 造成的固定/百分比伤害+30%。
     *
     * ⚠️ 为什么不写 ws 的回合槽：`ws` 每回合 `memset` 清空，而异常状态**没有**"每回合重写"
     * 的注册点（它不在时点桶里、不参与断回合）→ 写 ws 会退化成"只在施加那回合生效"。
     * 所以一律用"常驻条目 + 回调里实时 `has_active_abnormal_status`"。
     * 由 `init_battle()` / `clearAllEffects()` 调用。
     */
    void install_default_abnormal_mods();

    /**
     * 安装默认挡伤（BLOCK 阶段，BLOCK 类别）。
     * 把 RuleCenter 的"次数型免伤"（ImmunityType::DAMAGE，如"免疫下1次攻击伤害"）
     * 接进伤害结算管线：命中 → 归零本次伤害 + consume_immune 扣一次。
     *
     * ⚠️ 为什么必须走管线而不是在 deal_damage/stage_simple_attack_damage 里 inline 判断：
     *   免伤属于"挡伤"一族，须吃与其它挡伤同一道抑制门（damage_suppress_mask）——
     *   被"挡伤失效"（蚀砚之泪≥4滴）压制时**既不触发也不扣次数**，次数保留到压制解除。
     *   inline 判断在抑制门之外，会绕过它。BLOCK 阶段排在 DETECT 之前，故挡下后
     *   DETECT 的"受高伤"触发（回血/弹伤/转化）因 final<=0 自然不成立。
     * 每次攻击伤害结算前确保已安装（init_battle / clearAllEffects 后调用）。
     */
    void install_default_damage_block();

    /**
     * 安装默认增伤（AMP 阶段，AMP 类别）。
     * 把 `ws.damage_add_pct[attacker]`（**通用**增伤·加算）与 `ws.damage_add_flat[attacker]`
     * （通用增伤·固定值）接进伤害结算管线：final = final * (100 + pct) / 100 + flat。
     * 「额外提升X%」一族走 `install_default_damage_amp_extra`（乘法，另一个阶段）。
     *
     * ⚠️ 为什么走 ws 而不是让效果直接注册管线回调（"下N回合伤害翻倍"类，如 776）：
     *   管线回调一旦注册就永久驻留，既不能随回合过期、也不能被断回合作废。
     *   放 ws 后由**回合效果**每回合写入（见 effect_set_damage_amp）：ws 每回合 reset 天然清空，
     *   效果走时点桶 → 断回合/切换作废免费获得。
     * 只对攻击方生效（bucket_owner == resolvedDamage.attackerId），防御方的桶不参与。
     * 每次攻击伤害结算前确保已安装（init_battle / clearAllEffects 后调用）。
     */
    void install_default_damage_amp();

    /**
     * O(1) 查询目标是否还有回合类效果
     */
    bool has_round_effects(int robotId) const {
        if (robotId < 0 || robotId > 1) {
            return false;
        }
        // 死亡反应豁免并不等于断回合豁免，有限期清场节点仍算回合类效果。
        return skills_effects.active_round_count(robotId) > 0
            || soul_mark_effects.active_round_count(robotId) > 0
            || death_cleanup_effects.active_round_count(robotId) > 0;
    }

    //--- 日志 ---
    void log_operation(const std::string& op) {
#ifdef BATTLE_OP_LOGGING
        operation_log_ += op;
        operation_log_ += "|";
#endif
    }

    std::string get_operation_log() const { return operation_log_; }
    void clear_operation_log() { operation_log_.clear(); }

      // 新窗口：双方都未交，"先交成的一方"随之作废。
      void reset_operation_collection() { operation_collected = {false, false}; first_submitted_side = -1; }
      bool has_collected_both_operations() const {
          return std::all_of(operation_collected.begin(), operation_collected.end(), [](bool v) { return v; });
      }

    // **操作记录改写**唯一入口：收包转化（玄武 EXPEL）与锚点机器填参都走这里（先例=朝曦9901006直写）。
    // 改写发生在 accepted 判定之后，不影响操作接受。全注：详: 内核注#rewrite_round_choice
    void rewrite_round_choice(int side, int action_type, int index) {
        roundChoice[side][0] = action_type;
        roundChoice[side][1] = index;
    }

    // 「场下源抑制」门（LEAVE_CAUSE_RECLASS 非豁免票）：场域开+源在场下→不通过（判据同 offstage_source_suppressed）。
    // 以回调注入进 has_leave_cause_reclass（rule_center 只持 forward decl）。全注：详: 内核注#reclass_offfield_gate_pass
    bool reclass_offfield_gate_pass(int owner, int mark_id) const {
        const int src_slot = find_mark_in_roster(owner, mark_id);
        return !(block_offstage_to_onstage && src_slot != on_stage[owner]);
    }

    //--- 便利方法 ---
    ElfPet& getPet(int robotId) { return seerRobot[robotId].elfPets[on_stage[robotId]]; }
    int opponent(int robotId) const { return 1 - robotId; }

    //--- 生命周期与位置判定（消逝 / 有效序列）---
    // 判据只有一处：**消逝 ⇔ hp<=0 且体力上限<=0**（spirit_lifecycle.h 头注释解释了
    // 为什么"上限==0"能与"被消逝"严格等价——所有数值削减都经 reduce_max_hp_* 且下限钳 1）。
    // 全部为 inline 成员：插件不链接 sim_core，这些查询必须头内可用。
    bool is_vanished(int side, int slot) const {
        if (side < 0 || side > 1 || slot < 0 || slot >= 6) {
            return false;
        }
        const ElfPet& pet = seerRobot[side].elfPets[slot];
        return pet.hp() <= 0
            && pet.numericalBase[NumericalPropertyIndex::HP] <= 0;
    }

    // 有效序列 = {0..5} 去掉已消逝，保持升序。**这就是"相邻/隔位/首末位"的判定基准**：
    // 官方 idx=56「当二边精灵被消逝时会跨1位，直接跳过该精灵位置」——
    // 阵亡**仍占位**（"相邻或隔位精灵只要满足任意一边死亡就可以拿到效果"），
    // 只有消逝才挖空。所以这里只剔消逝，不剔阵亡。
    //
    // 为什么不压缩数组：slot 是全引擎的全局身份（on_stage / roundChoice / bound_slot /
    // soulmark_storage / 各类免疫中心都按 slot 索引），压缩会让一个回合内的在途索引全失效。
    // 数组是本体（定长、保身份），有效序列是视图（按需推导）——同 CLAUDE.md 原则 3。
    // 6 个元素按需算，成本可忽略；**不做常驻缓存**（省掉一套失效逻辑）。
    int effective_size(int side) const {
        if (side < 0 || side > 1) {
            return 0;
        }
        int n = 0;
        for (int slot = 0; slot < 6; ++slot) {
            if (!is_vanished(side, slot)) {
                ++n;
            }
        }
        return n;
    }

    // 槽位在有效序列中的序号（0 起）；已消逝返回 -1。官方用例（薇在 3 号位）：
    // 4 号被消逝后，序列 {0,1,2,4,5} 里 {1,5} 是隔位、{2,5} 是相邻——与本函数一致。
    int effective_pos(int side, int slot) const {
        if (side < 0 || side > 1 || slot < 0 || slot >= 6 || is_vanished(side, slot)) {
            return -1;
        }
        int pos = 0;
        for (int s = 0; s < slot; ++s) {
            if (!is_vanished(side, s)) {
                ++pos;
            }
        }
        return pos;
    }

    // 有效序号 → 槽位（反查）；越界返回 -1。
    int slot_at_effective_pos(int side, int pos) const {
        if (side < 0 || side > 1 || pos < 0) {
            return -1;
        }
        int cur = 0;
        for (int slot = 0; slot < 6; ++slot) {
            if (is_vanished(side, slot)) {
                continue;
            }
            if (cur == pos) {
                return slot;
            }
            ++cur;
        }
        return -1;
    }

    // 有效序列上距 slot 偏移 k 的**槽位**（k=1 相邻位，k=2 隔位——官方"相邻/隔位"是
    // 同一族，只在 ±1 与 ±2 上不同）。越界或自身已消逝返回 -1。
    int effective_neighbor(int side, int slot, int k) const {
        const int pos = effective_pos(side, slot);
        if (pos < 0) {
            return -1;
        }
        const int target = pos + (k < 0 ? -(-k) : k);
        return slot_at_effective_pos(side, target);
    }

    // 首位 = 有效序列第 1 个；末位 = 有效序列最后一个。
    // ⚠️ 待实测：官方文章只对"相邻/隔位"明写了消逝会跳过，首位/末位只有"不过多阐述"。
    //    这里按同理实现（跳过已消逝），若实测相反改这两个函数即可。
    bool is_effective_first(int side, int slot) const {
        return effective_pos(side, slot) == 0;
    }
    bool is_effective_last(int side, int slot) const {
        const int pos = effective_pos(side, slot);
        return pos >= 0 && pos == effective_size(side) - 1;
    }

    // 额外精灵计数（按状态）。额外精灵**只**参与"不在场/全部阵亡"两类口径，
    // 不参与"背包/场下"——计数口径统一由 count_dead 表达（见 battle_primitives.h）。
    int count_extra_spirits(int side, ExtraSpiritState state) const {
        if (side < 0 || side > 1) {
            return 0;
        }
        int n = 0;
        for (const ExtraSpirit& es : extra_spirits[side]) {
            if (es.state == state) {
                ++n;
            }
        }
        return n;
    }

    //--- 魂印源查询（源空间判定）：owner 方6槽找"携带指定魂印id且存活"，-1=未找到（inline 供插件直调）---
    // 用途=判"源在场上还是场下"（2513场域/903之赐）；每方同魂印唯一无歧义；只认存活（消逝 hp=0 天然覆盖）。
    // 全注：详: 内核注#find_pet_with_soulmark
    int find_pet_with_soulmark(int owner, int soulmark_id) const {
        if (owner < 0 || owner > 1 || soulmark_id <= 0) {
            return -1;
        }
        for (int slot = 0; slot < 6; ++slot) {
            const ElfPet& pet = seerRobot[owner].elfPets[slot];
            if (pet.hp() > 0 && pet.soulMark.id == soulmark_id) {
                return slot;
            }
        }
        return -1;
    }

    // 源空间定位（两轴模型的**空间轴**用，2026-09-19）：只剔**消逝**，阵亡照算。
    // 官方空间定义（语料 idx=149）"背包/场下＝消逝除外"里阵亡仍占位——死亡的场下星皇
    // 照样算"场下提供"。与 find_pet_with_soulmark（hp>0，更新器停刷新用）的差别就在
    // "hp<=0 但未消逝"这一格；已消逝 → 两个查找都返回 -1。
    int find_mark_in_roster(int owner, int soulmark_id) const {
        if (owner < 0 || owner > 1 || soulmark_id <= 0) {
            return -1;
        }
        for (int slot = 0; slot < 6; ++slot) {
            const ElfPet& pet = seerRobot[owner].elfPets[slot];
            if (!is_vanished(owner, slot) && pet.soulMark.id == soulmark_id) {
                return slot;
            }
        }
        return -1;
    }

    // 场下体力/PP 写入门（武心婵 4500，2026-09-19）：true = 该宠当前受
    // 「位于出战背包时，双方场下的精灵体力、PP值均不会减少」保护，写入应被跳过。
    // 只护**场下**（slot == on_stage 的那只不归这条规则）；RuleCenter 查询见
    // RuleCategory::OFF_FIELD_PROTECT。生命周期：战斗开始授一次（TEAM 永久）+
    // 宿主 EVENT_VANISH 推送撤销——死亡**不**清（官方"位于背包＝消逝除外"，阵亡仍在背包）。
    // ⚠️ 场下写入路径新增时必须先查这里（见 zha_liumeng_curse.cpp 连锁归零先例）。
    bool off_field_stats_protected(int side, int slot) const {
        if (side < 0 || side > 1 || slot < 0 || slot >= 6) {
            return false;
        }
        if (slot == on_stage[side]) {
            return false;
        }
        if (rule_center_.has_off_field_protect(side)) {
            return true;
        }
        // [神谕]（启灵元神 1581 子句③，2026-09-21 桥接）：自身在出战背包时，己方所有
        // 不在场精灵若体力低于最大体力的 1/2 则无法受到削弱体力的影响（语料 idx=439
        // 实测：半血以下免疫炸背包）。holder 在背包 = roster 在位（find_mark_in_roster：
        // 阵亡照算、消逝即失效——与神印同一套消逝敏感口径）。1581 硬编码在此为
        // **查询桥**：防炸背包必须在任何场下写入处可见，实现/状态在
        // soul_lib/qiling_1581.cpp。
        const ElfPet& pet = seerRobot[side].elfPets[slot];
        if (find_mark_in_roster(side, 1581) >= 0) {
            const int max_hp = pet.numericalBase[NumericalPropertyIndex::HP];
            if (max_hp > 0 && pet.hp() * 2 < max_hp) {
                return true;
            }
        }
        return false;
    }

    //--- 登场先后角色位（2026-09-22 官方判定，贴吧《神罗测试》/涂蝶-百鬼视频）---
    // 房主（被挑战方）侧：共享时点（PROTECTION_1/ENTER_EXIT_STAGE 部署桶等）按
    // 房主先、挑战方后结算；**首回合双方中切强制房主先登场，不看提交顺序**
    // （涂蝶砥砺先挂→百鬼登场转化才吃得到）；第二回合起双中切按提交顺序
    // （先切先登场——百鬼必须后切才能转化先登场者挂的砥砺）。
    int host_side = 0;
    int challenger_side() const { return 1 - host_side; }
    // 首回合双中切的挑战方切换缓冲（房主未提交时先到 → 暂存，两输入齐后按房主→
    // 挑战方应用）；每回合 ROUND_COMPLETION 重置。-1 = 无缓冲。
    int deferred_switch_slot[2]{-1, -1};

    //--- 强制驱逐待决位（effect_des 402）：**单写者=效果插件**，三消费者=legal过滤/收包校验/ROUND_START锚点 ---
    // 置位后下次锚点必消费（守卫失败也清）；补位候选排除 is_locked（用户口径，与死亡补位绕锁是两条规则）。
    // 机制族总览/裁决全注：详: 内核注#forced_expel_pending
    int forced_expel_pending[2]{0, 0};

    //--- 「被击败效果失效」压制位（百罗鬼帝 2085 诅咒包，2026-09-22）---
    // 语义：side 的**当前在场宠**的被击败效果无法触发——其被击败时，
    //   ① 该方的"被击败时/被击败后"时点桶（BATTLE_DEFEAT_STATUS / BATTLE_AFTER_DEFEATED）
    //     整体跳过（execute_registered_actions 门）；
    //   ② 该方自己的 EVENT_DEATH 监听不再投递（event_center deliver 门）。
    // 存放位在 event_center_.defeat_effects_suppressed（头包含层次所限，见那边注释）；
    // 这里给插件/场景一套带语义的读写口。生命周期归魂印管：挂诅咒包的 granting 方
    // 在场期间置位、离场清零。
    // 范围口径：按**方**压（引擎的死亡时点桶/事件没有"哪只宠"的绑定信息），挂载方
    // 只在"被诅咒宠是该方在场宠"时才置位——场下宠的被击败效果不受影响。
    // 免死拦截器（DeathInterceptor）**不在**压制面：官方对"被击败效果失效是否连免死
    // 一起废"无实证，拦截器层若要并入需单独拍板。
    void set_defeat_effects_suppressed(int side, bool on) {
        if (side >= 0 && side <= 1) {
            event_center_.defeat_effects_suppressed[side] = on;
        }
    }
    bool is_defeat_effects_suppressed(int side) const {
        return side >= 0 && side <= 1 && event_center_.defeat_effects_suppressed[side];
    }

    //--- 设置当前玩家 ---
    void set_current_player(int player_id) { current_player_id_ = player_id; }

    //--- 状态同步 ---
    std::string getStateJson() const;
    // Room diagnostics can exclude packets that arrived after the compared batch.
    std::string getFullStateJson(bool include_pending_input = true) const;

    // Core-owned replay for this advance (native branching or a legacy probe).
    // Never inherited by a clone; the controller takes the record at a safe pause.
    std::optional<BinaryChanceReplay> binary_chance_replay;

private:
    friend class BattleClone;
    struct LethalDamageBinding {
        int slot;
        int stage_epoch;
        int source_effect_id;
        LethalDamageHook fn;
    };
    std::array<std::vector<LethalDamageBinding>, 2> lethal_damage_hooks_;
    struct LethalDamageDispatch {
        bool active = false;
        bool superseded = false;
    };
    std::array<LethalDamageDispatch, 2> lethal_damage_dispatch_{};

    // Bind local references without running equipment, plugin or battle setup.
    BattleContext(IControlBlock*, const SeerRobot[], SbsRng);
};

#endif
