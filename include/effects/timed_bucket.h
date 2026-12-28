#ifndef TIMED_BUCKET_H
#define TIMED_BUCKET_H

// 时点桶容器：按 State 触发的效果容器。
//
// 封装一整套"注册 → 同源去重 → 到时点执行 → 过期清理 → epoch 作废"的生命周期，
// 对应 docs/02-效果系统/效果系统内核设计.md 的"时点桶"概念。
//
// 设计动机：技能桶与魂印桶原先各自是裸的
//   unordered_map<State, array<map<uint64_t, ContinuousEffect>, 2>>
// 且共用同一份注册/执行/清理代码（分别散在 BattleContext::registerEffect /
// execute_bucket_actions / cleanup_expired_effects 里）。抽成一个类后：
//   - 新增一类"按 State 触发的容器"（如回合首时点的更新器桶）只需多声明一个成员；
//   - 回合计数 active_round_count_ 与桶内容绑定，不再有"必须与桶同步的影子索引"；
//   - 清理判定谓词只写一次（原先计数的 pass 与删除的 pass 各写了一遍，有漂移风险）。
//
// ⚠️ 插件边界（CLAUDE.md 3.9）：moves_lib / soul_lib 不链接 sim_core，只能调
//    **inline 方法**。因此 register_effect 是头文件内联的——它是插件注册效果的唯一入口
//    （插件此前是自己手抄一套 registerEffect 逻辑，见 resources/moves_lib/lib_1.cpp 历史）。
//
// ★ P2 克隆优化（2026-11-29）：TimedEffectMap 的映射值从 unique_ptr<ContinuousEffect>
//   改为 **ContinuousEffect 值**（共享不可变核 + 逐实例元数据，见 continuousEffect.h）。
//   桶拷贝/克隆从"逐节点 make_unique 深拷（Effect 字符串 + args 向量逐个分配）"退化为
//   "逐节点 map 节点 + 核指针 + 几十字节元数据"；键（map<uint64_t>）、匿名键游标
//   next_anonymous_key_、回合计数 active_round_count_ 语义逐位保留。蓝图
//   materialize 直接插 buckets_ 的路径不变（battle_clone.cpp copy_bucket）。

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <vector>

#include <effects/continuousEffect.h>
#include <fsm/state.h>

class BattleContext;

// 单个时点、单个 owner 的效果集合。key = 同源去重键（见 timed_effect_key）。
// P2：映射值 = ContinuousEffect 值（共享核 + 元数据），无 unique_ptr 间接层。
using TimedEffectMap = std::map<uint64_t, ContinuousEffect>;
// 桶本体：[State][owner] → 效果集合。
using TimedBucketMap = std::unordered_map<State, std::array<TimedEffectMap, 2>>;

// 有来源效果的键占高 32 位非零空间。匿名键由各桶独立分配，
// 克隆时复制分配游标，避免分支共享进程级可变计数器。
inline uint64_t timed_effect_key(const ContinuousEffect& effect) {
    const int eid = effect.getEffectId();
    const uint64_t lo = static_cast<uint32_t>(eid > 0 ? eid : 0);
    return (static_cast<uint64_t>(effect.source_id_) << 32) | lo;
}

class TimedBucket {
public:
    // 注册一个效果到 (trigger, owner) 时点。
    // epoch_valid_id = 注册时该 owner 的 BattleContext::round_effect_valid_id
    //   —— 绑进 effect->valid_id_，供断回合/切换作废时 O(1) 比对。
    //
    // 行为（与重构前的 BattleContext::registerEffect 逐行等价）：
    //   ① 回合类效果 → active_round_count_++
    //   ② valid_id_ = epoch（不仅回合类：次数类 ON_STAGE 效果切换时也能惰性作废）
    //   ③ 同源去重：同 key 旧效果被覆盖；旧的若是回合类 → 计数回滚（下限 0）
    inline void register_effect(State trigger, int owner,
                                std::unique_ptr<ContinuousEffect> effect,
                                int epoch_valid_id) {
        if (!effect) {
            return;
        }
        register_effect(trigger, owner, std::move(*effect), epoch_valid_id);
    }

    // 右值版：调用方直接把节点交进来，省掉 unique_ptr 中间层的一次堆分配。
    // P2 之后映射值本来就是 ContinuousEffect 值语义，这层指针只是历史接口形状——
    // 三处热路径（魂印重注册 / 技能两处注册）每次注册都为它分配一次外壳。
    // 语义与指针版逐行相同（含 owner 越界早退、匿名键分配、回合计数回滚）。
    inline void register_effect(State trigger, int owner, ContinuousEffect&& effect,
                                int epoch_valid_id) {
        if (owner < 0 || owner > 1) {
            return;
        }
        TimedEffectMap& effects = buckets_[trigger][owner];
        uint64_t key;
        if (effect.source_id_ > 0) {
            key = timed_effect_key(effect);
        } else {
            // Low 32 bits are reserved for anonymous entries. Check even keys
            // inserted directly through at(); never overwrite an existing entry.
            while (next_anonymous_key_ <= UINT32_MAX && effects.count(next_anonymous_key_)) {
                ++next_anonymous_key_;
            }
            if (next_anonymous_key_ > UINT32_MAX) {
                throw std::overflow_error("timed bucket anonymous key space exhausted");
            }
            key = next_anonymous_key_++;
        }
        if (effect.isRoundEffect() && !effect.isActionOneShot()) {
            ++active_round_count_[owner];
        }
        effect.valid_id_ = epoch_valid_id;
        auto it = effects.find(key);
        if (it != effects.end() && it->second.isRoundEffect()
            && !it->second.isActionOneShot()) {
            --active_round_count_[owner];
            if (active_round_count_[owner] < 0) {
                active_round_count_[owner] = 0;
            }
        }
        // P2：节点 = 值语义（共享核移交 + 元数据值移交）；旧节点（如有）随赋值
        // 析构，其核引用计数随之释放（程序/参数生命周期语义不变）。
        // ⚠️ 不走 operator[]：ContinuousEffect 无默认构造（同 Effect 的口径），
        // 覆盖与新增分别走赋值 / emplace_hint。
        if (it != effects.end()) {
            it->second = std::move(effect);
        } else {
            effects.emplace_hint(effects.end(), key, std::move(effect));
        }
    }

    // 执行 (state, owner) 时点上所有未过期、未被作废的效果。
    // - ON_STAGE 效果：valid_id_ 与 ctx->round_effect_valid_id[owner] 不符 → 跳过执行
    //   （等待 cleanup 统一移除；TEAM 效果不检查版本号）
    // - once_ 效果：本趟执行后移除（下回合重注册再生效）
    // 在 .cpp：需要完整的 BattleContext 类型。
    void execute_at(State state, int owner, BattleContext* ctx);

    // 清理：(a) 自然过期（isExpired）、(b) 被 epoch 作废的 ON_STAGE 效果。
    // 同时扣减 active_round_count_。判定谓词只在此处写一次。
    void cleanup(int current_round, const int (&epoch_valid_id)[2]);

    // 断回合（消"回合类效果"）：只终结**回合类**条目并移除；常驻魂印（duration=-1）
    // 与 TEAM 条目保留 —— 作废它们是切换/清场（invalidate_on_stage_effects 递增
    // epoch）的职责。旧实现由 BattleContext 递增 epoch 一刀切，会把 STAGE 常驻魂印
    // 误杀（圣灵谱尼七刻印被神圣复苏的"消双方回合类效果"清掉，2026-09-22 实测）。
    inline void break_round_effects(int owner, int current_round) {
        if (owner < 0 || owner > 1) {
            return;
        }
        // ⚠️ 断回合发生在某个时点桶的执行途中（1237 就在 SKILL_EFFECT 时点跑），
        // 这里**只标记过期、不做 erase**——执行途中 erase 同桶条目会使外层迭代器失效。
        // 实际移除交给 cleanup / execute_at 的 isExpired 惰性路径（计数一并扣减）。
        for (auto& [state, per_player] : buckets_) {
            (void)state;
            for (auto& [key, effect] : per_player[owner]) {
                (void)key;
                if (effect.isRoundEffect() && !effect.isActionOneShot()
                    && !effect.isExpired(current_round)) {
                    effect.force_expire(current_round);
                }
            }
        }
    }

    // 断回合后把**常驻**条目（isRoundEffect()==false）的 epoch 刷到最新：
    // 断回合的 epoch 递增只该终结回合类条目和规则中心票，常驻魂印（七刻印等）
    // 不属于回合类，刷 epoch 让它们在作废浪潮中幸存（切换作废路径不刷新，照常死）。
    inline void refresh_permanent_epoch(int owner, int epoch) {
        if (owner < 0 || owner > 1) {
            return;
        }
        for (auto& [state, per_player] : buckets_) {
            (void)state;
            for (auto& [key, effect] : per_player[owner]) {
                (void)key;
                if (!effect.isRoundEffect()) {
                    effect.valid_id_ = epoch;
                }
            }
        }
    }

    // 作废后归零回合计数（epoch 递增由 BattleContext 负责——该 epoch 由两个桶共享）。
    void reset_round_count(int owner) {
        if (owner >= 0 && owner <= 1) {
            active_round_count_[owner] = 0;
        }
    }

    void clear() {
        buckets_.clear();
        active_round_count_[0] = 0;
        active_round_count_[1] = 0;
    }

    int active_round_count(int owner) const {
        return (owner >= 0 && owner <= 1) ? active_round_count_[owner] : 0;
    }

    bool empty_at(State state, int owner) const;

    // 直接访问某个 (时点, owner) 的效果集合（供查询模板/调试/测试用）。
    // 非 const 版按需插入空桶（语义同先前的 operator[]）。
    TimedEffectMap& at(State trigger, int owner) { return buckets_[trigger][owner]; }
    const TimedEffectMap& at(State trigger, int owner) const;

    // 遍历全部桶（供 getFullStateJson 输出）。
    const TimedBucketMap& all() const { return buckets_; }

private:
    friend class BattleClone;
    TimedBucketMap buckets_;
    uint64_t next_anonymous_key_ = 1;
    // 本桶内回合类效果的计数（O(1) 查"是否还有回合类效果"，供 break_round_effects 用）。
    // 与桶内容在一处维护，故不存在与桶不同步的可能。
    int active_round_count_[2] = {0, 0};
};

#endif  // TIMED_BUCKET_H
