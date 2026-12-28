#include <utils/sbs_rand.h>
#ifndef SKILLS_H
#define SKILLS_H

#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>
#include <db/official_data_repository.h>
#include <effects/effect.h>
#include <effects/effect_unit.h>
#include <entities/effect_param.h>
#include <plugin/plugin_interface.h>

// Forward declare BattleContext and State
class BattleContext;
enum class State;
enum class SkillType {
    Physical = 0,
    Special = 1,
    Attribute = 2,
};

// 技能可用性修饰类型：用于处理“可无视PP/不可无视PP”等动态效果。
enum class SkillUsabilityEffectType {
    IgnorePP,
    ForceRespectPP,
};

struct SkillUsabilityEffectEntry {
    int effectId = -1;
    SkillUsabilityEffectType type = SkillUsabilityEffectType::IgnorePP;
    bool active = true;
};

// 选择期：技能能否被选中（在操作确认时检查，早于先手权判定）
enum class SkillSelectionResult {
    SELECTABLE,   // 可选
    PP_EMPTY,     // PP 耗尽
    LOCKED,       // 被锁定/封印，无法选择
};

// 执行期：本次技能使用能否成功（先手权判定后、轮到出手时检查）
enum class SkillUsageResult {
    OK,      // 可用
    MISS,    // 未命中（命中率判定失败）
    SEALED,  // 被无效类拦截（盔/威/封属，已消费次数）→ SKILL_INVALID + 补偿
    HIT_INVALID,  // 命中失效类拦截（SEAL_ATTRIBUTE_HIT）→ 技能照常命中、效果失效、无补偿
};

// SkillEffectNode - 技能分支中的单个注册节点
//
// effect 做什么，由 Effect 模板本身负责；
// registerState 则属于 skill 调度层，决定“什么时候把 effect 挂出去”。
//
// ⚠️ 这里曾有一支 `usePendingTrigger / pendingObserveState` —— 把效果登记为"未来触发器"
//    （`BattleContext::pending_effects`），等某个时点再落地。已删除（2026-09-15，用户口径）：
//    它就是**高级监控**、不响应断回合，而**事件中心完全覆盖**了这个能力
//    （`EventCenter` + `register_watcher`，「当X发生时再挂效果」是它的本职）；
//    且 `resources/` 对它**零命中**——没有任何效果数据用过它，纯死重。
struct SkillEffectNode {
    Effect effect;
    State registerState;

    SkillEffectNode(Effect effect_, State registerState_)
        : effect(effect_)
        , registerState(registerState_) {}
};

// ── 不可变技能体（克隆优化 P1，2026-11-29）─────────────────────────────────
// 装配期（loadSkills）一次性构建，**此后战斗期只读**；跨拷贝共享（shared_ptr）。
// Skills 拷贝 / ElfPet 拷贝 / 克隆蓝图物化只搬这一个指针（同一对象语义，
// db_effect 克隆场景断言 program 指针相等），消除克隆最贵的 roster 节点深拷
// （实测占克隆 60-80%、约 1200-3000 次堆分配/次）。
//
// 共享纪律（写点白名单，全仓 grep 复核 2026-11-29）：
//   · 本体四成员只在 loadSkills 装配期写入；战斗期写点只有 Skills 的
//     可变面（pp/maxPP/is_locked/usabilityEffects，全部按 Skills 实例存放、
//     拷贝时按值搬运——同队同技能槽共享本体时绝不共享可变面）；
//   · 类型系统的兜底：Skills 持 `shared_ptr<const SharedSkillBody>`，战斗期
//     任何持有者都拿不到可变句柄；唯一写入口 add_effect_node 走写时复制
//     （装配期专用，见其注释）。
//   · 面板标量（id/name/power/accuracy/element 等静态面）留在 Skills 上：
//     全仓数百处直接成员读（含插件 ABI 面）不动，它们装配后同样不改、
//     按实例值拷贝，非共享状态，克隆成本为几十次标量赋值量级。
struct SharedSkillBody {
    std::vector<official_data::SkillEffectRecord> rawEffectRecords;
    // 效果分支表：官方 side_effect 解释出的效果调用序列按技能层结果拆桶。
    std::map<SkillExecResult, std::vector<SkillEffectNode>> effectBranches;
    // 选择期效果集合（含基值先制），on_selected 注册到 MOVE_RIGHT 时点。
    std::vector<SkillEffectNode> selection_effects_;
    // 解析程序在装载期一次性发布；每个解析效果持有同一程序和自己的根索引。
    std::shared_ptr<const ParsedEffectProgram> parsed_program;
};

class Skills {
public:
    Skills() = delete;
    // 空位构造（2026-09-26 上场少于 6 支持）：不查库、无效果、不可用——
    // 填充队伍空槽（0 号位必须为真实精灵，其余槽允许空位垫底）。
    struct EmptyPetTag {};
    explicit Skills(EmptyPetTag)
        : id(-1), body_(std::make_shared<SharedSkillBody>()) {
        name = "空位";
        maxPP = 0;
        pp = 0;
    }
    Skills(int id) : id(id) {
        if (!loadSkills()) {
            throw std::runtime_error("Failed to load skill with id: " + std::to_string(id));
        }
    }
    // 带词条参数覆盖的构造（调试台"词条编辑"线，2026-09-26）：overrides 在 loadSkills
    // 内于 rawEffectRecords 定型后、效果构建前应用——先改记录、后建效果。
    Skills(int id, const official_data::MonsterRecord& monster,
           std::vector<EffectParamOverride> arg_overrides = {},
           const DisabledEffects& disabled = {});
    // 拷贝战斗数据，共享不可变体（SharedSkillBody，见结构体注释）；可变面
    // （pp/maxPP/is_locked/usabilityEffects）与面板标量按实例值拷贝——同队同技能槽
    // 是常见形态，共享体绝不共享可变面。沿用现有拷贝语义：ElfPet 的移动也走这里。
    Skills(const Skills& other)
        : is_locked(other.is_locked)
        , maxPP(other.maxPP)
        , pp(other.pp)
        , id(other.id)
        , name(other.name)
        , type(other.type)
        , power(other.power)
        , accuracy(other.accuracy)
        , must_hit(other.must_hit)
        , critical_strike_rate(other.critical_strike_rate)
        , combo_min(other.combo_min)
        , combo_max(other.combo_max)
        , penetration_flags(other.penetration_flags)
        , priority(other.priority)
        , element{other.element[0], other.element[1]}
        , usabilityEffects(other.usabilityEffects)
        , carryEffects(other.carryEffects)
        , body_(other.body_) {}
    // 拷贝赋值与拷贝构造一样，不复制构造期的参数覆盖与禁用配置。
    Skills& operator=(const Skills& other) {
        if (this == &other) {
            return *this;
        }
        is_locked = other.is_locked;
        maxPP = other.maxPP;
        pp = other.pp;
        id = other.id;
        name = other.name;
        type = other.type;
        power = other.power;
        accuracy = other.accuracy;
        must_hit = other.must_hit;
        critical_strike_rate = other.critical_strike_rate;
        combo_min = other.combo_min;
        combo_max = other.combo_max;
        penetration_flags = other.penetration_flags;
        priority = other.priority;
        element[0] = other.element[0];
        element[1] = other.element[1];
        usabilityEffects = other.usabilityEffects;
        carryEffects = other.carryEffects;
        body_ = other.body_;
        return *this;
    }
    ~Skills() = default;
    // 计划从官方 SQLite 中加载技能静态层：
    // 1. 通过 official_data::OfficialDataStore / OfficialDataRepository 查 moves
    // 2. 读取 side_effect + effect_info，拆出本技能的效果序列与参数
    // 3. 再按本地映射规则生成 effectBranches
    bool loadSkills();
    bool skill_usable(const BattleContext* ctx = nullptr, int owner = -1) const;
    // ⚠️ 四个 usability 修饰方法**头内联**（2026-09-20 从 skills.cpp 迁入）：
    //   本条是"魂印/印记带来的 PP=0 仍可释放"的**按技能**通道（区别于 `ctx->ignore_pp`
    //   的按方旗标），首个生产调用方 = 空元行者之铭·叵「2号位的技能不受PP值限制」——
    //   按方旗标会把 1/3/4/5 号位一并放行，与"2号位"不符。插件不链接 sim_core，
    //   必须头内可用。纯数据操作（只碰 `usabilityEffects`），无布局变化。
    void register_usability_effect(int effectId, SkillUsabilityEffectType type, bool active = true) {
        for (auto& entry : usabilityEffects) {
            if (entry.effectId == effectId) {
                entry.type = type;
                entry.active = active;
                return;
            }
        }
        usabilityEffects.push_back(SkillUsabilityEffectEntry{effectId, type, active});
    }
    void set_usability_effect_active(int effectId, bool active) {
        for (auto& entry : usabilityEffects) {
            if (entry.effectId == effectId) {
                entry.active = active;
                return;
            }
        }
    }
    void remove_usability_effect(int effectId) {
        for (auto it = usabilityEffects.begin(); it != usabilityEffects.end(); ++it) {
            if (it->effectId == effectId) {
                usabilityEffects.erase(it);
                return;
            }
        }
    }
    void clear_usability_effects() { usabilityEffects.clear(); }
    static bool is_base_priority_effect(const Effect& effect) noexcept;
    static bool is_parsed_unit_effect(const Effect& effect) noexcept;
    Effect clone_effect(int effectId, EffectArgs args = {}) const;
    // 装配期/白盒注入专用写入口（写时复制，见 SharedSkillBody 的共享纪律）：
    // 把节点压入指定结果分支尾部。共享出去的旧体不受影响（值语义 = 旧深拷布局
    // 下的单实例可变性）；战斗期引擎代码不得调用。
    void add_effect_node(SkillExecResult result, SkillEffectNode node);
    // 装配期/白盒注入专用：对**本实例体的写时复制副本**执行 fn（可任意改写
    // 分支/选择期/原始记录），随后安装新体。旧共享者保持旧体——与旧深拷布局的
    // "逐实例成员可变"语义逐位一致。战斗期引擎代码不得调用（战斗期唯一合法的
    // 可变面是 pp/maxPP/is_locked/usabilityEffects）。
    template <class Fn>
    void with_forked_body(Fn&& fn) {
        auto fresh = std::make_shared<SharedSkillBody>(*body_);
        fn(*fresh);
        body_ = std::move(fresh);
    }
    // ── 不可变体只读访问面（原公开成员的访问器化，克隆优化 P1）──
    // 插件不链接 sim_core，全部头内联。语义与旧成员一致：只读。
    const std::vector<official_data::SkillEffectRecord>& rawEffectRecords() const noexcept {
        return body_->rawEffectRecords;
    }
    const std::map<SkillExecResult, std::vector<SkillEffectNode>>& effectBranches() const noexcept {
        return body_->effectBranches;
    }
    const std::vector<SkillEffectNode>& selection_effects() const noexcept {
        return body_->selection_effects_;
    }
    const std::shared_ptr<const ParsedEffectProgram>& parsed_program() const noexcept {
        return body_->parsed_program;
    }
    // 头内联：插件不链接 sim_core。视图保留原解析顺序和单元下标。
    std::span<const EffectUnit> parsed_units() const noexcept {
        return body_->parsed_program ? body_->parsed_program->units()
                                     : std::span<const EffectUnit>{};
    }

    //--- 三阶段生命周期 ---
    // 选择期（操作确认时）：技能能否被选中 → 立即注册先制等即时效果
    SkillSelectionResult query_selectable(const BattleContext* ctx, int owner) const;
    void on_selected(BattleContext* ctx, int owner);
    // 执行期（先手权判定后、轮到出手时）：本次使用能否成功（miss/封效果）
    SkillUsageResult query_usage(BattleContext* ctx, int owner);
    // 执行期主流程：命中/无效判定 → 注册对应分支效果到各时点桶。
    // 返回结果 + resolution flags（FSM 写回 workspace 供后续时点判断）。
    std::pair<SkillExecResult, SkillResolutionFlags> execute(BattleContext* ctx, int owner, State trigger_state);

private:
    // 词条参数覆盖：改装配体 rawEffectRecords 里的 args（arg_index = 模板 {n} 下标）。
    // 只能在 loadSkills 的 rawEffectRecords 定型后、效果构建前调用一次。
    void apply_arg_overrides(SharedSkillBody& body);

    // 把某结果分支下的效果节点注册到对应时点桶。
    // filter_hit_invalid=true 时按效果元数据 nullify.hit_effect_invalidatable 逐节点过滤（③层）。
    void register_branch(BattleContext* ctx, int owner, SkillExecResult result,
                         const SkillResolutionFlags& flags, bool filter_hit_invalid = false);

public:
    bool is_locked = false;
    // ⚠️ NSDMI：正常路径下 loadSkills() 会全部赋值（失败即 throw），这些默认值是
    //    保险丝——防将来出现"构造早退/缓存复用"路径时对象带着垃圾成员被读。
    int maxPP = 0;
    int pp = 0;  // pp == -1 -> 技能使用无限制
    int id = -1;
    std::string name;

    // 技能分类：与官方 moves.Category 对齐后再映射到本地枚举。
    SkillType type = SkillType::Physical;
    int power = 0;
    int accuracy = 0;
    bool must_hit = false;   // 必中：命中结算无视命中率
    float critical_strike_rate = 0.0f;

    //========== 连击（"1回合做 x~y 次攻击"）==========
    // 官方把"n次连击"与"威力提升n%/n点"并列为**变威力效果**（L453），伤害是
    // **一次伤害公式 × N**（不是 N 次独立结算），`×连击次数` 排在公式最后
    // （浮动 → 暴击抗性 → 暴击系数 → 连击次数，L101/L99）。
    // 静态基数按 DB 规则表 custom_skill_combo_rules 声明的下标从技能自己的 side_effect
    // 参数切片里取（J326 数据化，2026-11-05；原 combo_arg_indices/combo_fixed_range
    // 内核开关表已撤，种子见 tools/db_patches/j4/1608_combo_rules.sql——1608/1609/1610
    // 的 5~10 已是载体显式行参，内核无 {5,10} 常量）。每次技能使用掷一次写进
    // `ws.combo_view[owner]`；无规则行的技能是 1~1（退化）。
    // ⚠️ 目前只覆盖"静态 x~y 区间"那一层（16 个模板）；动态加数（1108/484/1795/1863/1930）
    //    与"连击上限修正谓词"（1500/1546/… 的条件句）见 docs/05-任务清单/待做-变威力与增减伤时点.md §2。
    int combo_min = 1;
    int combo_max = 1;

    // 连击次数掷点：**每次技能使用掷一次**，第一次/第二次结算共用同一个 N。
    // 区间退化（min==max，绝大多数技能是 1~1）时**不消耗随机数** —— 与"暴击率 0 短路"同理，
    // 保证没有连击的既有场景 rand 序列逐字节不变。
    int roll_combo_count(BattleContext& ctx, int owner) const;
    // 技能请求凭证（697"无视伤害限制"/699"无视攻击免疫"/强制执行等效果模板经 effect_meta 识别后合并）。
    // 攻击时由 materialize_attack_credential 并入 ws.attack_credential，作为"请求携带的凭证"，
    // 在 query_usage 门判定（先于效果注册）消费。force_execute 非穿透但同族（凭证位）。
    struct PenetrationFlags {
        bool ignore_attack_immunity = false;  // 穿"攻击免疫/狮盔"（699）
        bool ignore_damage_limit = false;     // 穿"伤害限制"（697）
        bool force_execute = false;           // 强制执行：必定命中 + 无视命中效果失效（2474 等）
        int  level = 0;                       // 0=无, 1=可穿盔
    };
    PenetrationFlags penetration_flags;
    int priority = 0;   // 先制等级：官方 priority + 本地调整值，数值越大越先行动
    int element[2] = {0, 0};  // 元素属性
    // 重量级只读载荷（rawEffectRecords/effectBranches/selection_effects_/解析程序）
    // 已上移进 SharedSkillBody（本类持 shared_ptr<const>，拷贝即共享）——
    // 访问面见上方 rawEffectRecords()/effectBranches()/selection_effects()。
    // 词条参数覆盖（仅构造期输入，效果建成后即无用；拷贝构造/赋值不搬运——
    // 拷贝发生在战斗期，源对象的覆盖早已烧进不可变体）。
    std::vector<EffectParamOverride> arg_overrides_;
    // 效果禁用（2026-09-26 禁用基建）：loadSkills 过滤 rawEffectRecords 用
    //（skill_effects 按记录 effect_id 摘除）。
    DisabledEffects disabled_;

    // 技能可用性修饰列表：
    // 典型用途：魂印/印记带来的“PP=0 仍可释放”或“禁止无视PP”。
    std::vector<SkillUsabilityEffectEntry> usabilityEffects;

    // 携带类效果槽位（"携带此技能时魂印/专属特性…"族，2026-09-19 拍板恢复）：
    // loadSkills 装载时逐条 rawEffectRecords 查 EffectFactory 携带注册表，命中即把
    // (effect_id, fn) 装进本槽；init_battle 的携带扫描只读本槽、不再查注册表——
    // "加载期识别、战斗期只读"两段分离（见 CarryEffectFn 注释）。
    // 纯数据成员（函数指针 + id），每条 side_effect 至多一条，随 rawEffectRecords 保序。
    // 曾因 Skills 布局 UB（Effect 成员未初始化，已修）被临时拿掉，根因修复后按用户拍板恢复原设计。
    std::vector<std::pair<int, CarryEffectFn>> carryEffects;

private:
    // 不可变体（克隆优化 P1）：装配期由 loadSkills 一次性构建并发布，此后战斗期
    // 只读、跨拷贝共享。shared_ptr<const> = 编译期兜底，任何持有者都改不了；
    // NSDMI 空体是保险丝（正常路径 loadSkills 会整体替换）。
    std::shared_ptr<const SharedSkillBody> body_ = std::make_shared<SharedSkillBody>();
};

#endif // SKILLS_H

// ── 内核记账效果清单（2026-09-29）────────────────────────────────────────
// 697/699（穿透凭证族）由 penetration_flags_for_effect 在技能加载期并入
// penetration_flags，**不注册 SKILL_EFFECT**（穿透在 query_usage 门判定消费，
// 注册 HIT 分支时机太晚）——功能完整但 registry dump 里缺席，控制台覆盖率
// 徽标误报"未实现"（697×85 / 699×99 技能引用，假阳性黑洞）。dump 端用本清单
// 并集补账；新增内核硬编码效果时同步维护此表。
const std::vector<int>& kernel_penetration_effect_ids();
