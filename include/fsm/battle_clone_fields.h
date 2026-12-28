#ifndef SBS_BATTLE_CLONE_FIELDS_H
#define SBS_BATTLE_CLONE_FIELDS_H

// ═══════════════════════════════════════════════════════════════════════════
// BATTLE_CLONE_FIELDS —— 克隆蓝图的单源字段表（唯一 X-macro 清单）
//
// owned_from_pause 复制的**全部**对局状态都在这张表里登记一次，同一张表展开出：
//   ① 克隆蓝图结构（src/fsm/battle_clone.cpp 的 CloneBlueprint 成员声明）
//   ② build 写入（源 → 蓝图稠密标量区）
//   ③ materialize 读出（蓝图 → 副本，无失败路径）
//   ④ 漂移哨兵测试逐字段用例（test/scenario/scenario_battle_blueprint_drift.cpp）
//
// KIND 取值（第二列，决定蓝图成员与拷贝代码的生成方式）：
//   Scalar    单值（int/bool/enum/size_t 等），直接赋值；
//   CArray    原生 C 数组（可多维、可装 std::array/vector/聚合体）；build 深拷，物化递归 move；
//   StdArray  std::array（可嵌套装 vector/map），operator= 深拷贝；
//   Vector    std::vector，operator= 深拷贝；
//   String    std::string；
//   MapAny    关联容器（plugin_storage 的 FlatStorage、breakpoints 的 set）；
//   Component 组件：复制语义超出"一份值拷贝"的成员，走 battle_clone.cpp 里的
//             **专用写手**（build 校验+装配进蓝图载荷，materialize 接管/重绑）。
//             蓝图成员类型由 BC_PAYLOAD_<名字> 映射给出；新增组件条目若漏配映射
//             或写手，蓝图类型缺失直接编译失败。
//
// 漂移闸（三道）：
//   1. 战斗级：tools/agents/battle_context_members.manifest 对 battleContext.h
//      class BattleContext 体内成员声明行做稳定 hash，build.sh 里对账——
//      **新增字段必须登记进本表并同步 manifest，否则闸红**；
//   2. 表尾 kBattleCloneFieldCount + static_assert 下界 tripwire：表被意外缩减
//      （合并丢行）直接编译失败；
//   3. 本表的 ordinal 枚举被 materialize 的 MUT 分段开关与哨兵测试共用，
//      表序变化会同步传导到逐字段用例（跳过/断言跟着走，不会静默错位）。
//
// ⚠️ 表序 = materialize 写序，不得随意重排：event_center_ 的 sink 重绑依赖
//    tape_ 先落位（镜像 oracle 钉死契约）。准入校验的顺序与诊断文案见
//    battle_clone.cpp 的 build 段——与表序独立，保持历史行为逐字不变。
// ═══════════════════════════════════════════════════════════════════════════

enum class BattleCloneFieldKind {
    Scalar,
    CArray,
    StdArray,
    Vector,
    String,
    MapAny,
    Component,
};

// 宏体内只允许 /* */ 注释（// 会吃掉续行反斜杠——翻译阶段 2 行拼接先于阶段 3 注释剥离）。
#define BATTLE_CLONE_FIELDS(X)                                                                     \
    /* ── 组件（专用写手：build 校验+装配，materialize 接管/重绑；顺序 = 物化写序）──           */ \
    X(skills_effects,         Component) /* 技能桶：逐节点深拷 + 匿名键游标/回合计数逐位复刻       */ \
    X(soul_mark_effects,      Component) /* 魂印桶（先于套装/技能执行）                             */ \
    X(suit_effects,           Component) /* 套装桶                                                 */ \
    X(passive_effects,        Component) /* 被动桶（不受"本回合未出手"守门）                        */ \
    X(death_cleanup_effects,  Component) /* 死亡清场桶（R12）：非审计节点，整桶拒绝                 */ \
    X(updater_effects,        Component) /* 更新器桶（回合首重注册）                               */ \
    X(damage_pipeline_,       Component) /* 红伤管线：clone_into 校验即装配（回调准入在 build）     */ \
    X(pink_damage_pipeline_,  Component) /* 粉伤管线                                               */ \
    X(rule_center_,           Component) /* 规则票 all_ + 分配游标 + 回合计数（回调准入在 build）   */ \
    X(tape_,                  Component) /* 事件带前缀完整复制（compare_battle_mirror_step 钉死）   */ \
    X(event_center_,          Component) /* watchers/by_type/next_id/压制位 + sink_ 重绑副本 tape   */ \
    /* ── 值字段（稠密标量区，逐位赋值；顺序沿用原 COPY 宏清单）──                                */ \
    X(on_stage,               CArray)                                                              \
    X(roundCount,             Scalar)                                                              \
    X(uuid,                   Scalar)                                                              \
    X(currentState,           Scalar)                                                              \
    X(ws,                     Component) /* 回合工作层整层（combo 钩子准入钉空后整层值拷贝）        */ \
    X(plugin_storage,         MapAny)                                                              \
    X(abnormal_status_end_round, StdArray)                                                         \
    X(anomaly_duration_cap,   CArray)                                                              \
    X(anomaly_resist_low_penalty, CArray)                                                          \
    X(round_effect_valid_id,  CArray)                                                              \
    X(watcher_valid_id,       CArray)                                                              \
    X(pipeline_valid_id,      CArray)                                                              \
    X(trait_state_,           Component) /* 登场特性槽 + 复制/抑制条目                             */ \
    X(anomaly_view_layers,    Component) /* K6 虚拟异常视图层数                                     */ \
    X(prev_round_preemptive_right, Scalar)                                                         \
    X(effect_arg_faults,      Component) /* 解包错误登记（追加式条目）                              */ \
    X(effect_arg_faulted,     Scalar)                                                              \
    X(effect_arg_fail_fast,   Scalar)                                                              \
    X(effect_arg_reported_,   Scalar)                                                              \
    X(effect_arg_faults_suppressed, Scalar)                                                        \
    X(hp_zero_converted,      CArray)                                                              \
    X(skill_use_seq,          CArray)                                                              \
    X(attack_boost_grants,    CArray)                                                              \
    X(crit_happened,          CArray)                                                              \
    X(force_execute_on_pp0,   CArray)                                                              \
    X(ignore_pp,              CArray)                                                              \
    X(pp_reverse,             CArray)                                                              \
    X(pp_retain_pet,          CArray)                                                              \
    X(cannot_act_round,       CArray)                                                              \
    X(hp_consume_marks,       Vector)                                                              \
    X(pending_skill_replacement, CArray)                                                           \
    X(elf_element_view,       CArray)                                                              \
    X(elf_element_view_bound_slot, CArray)                                                         \
    X(pink_reduce_pct,        CArray)                                                              \
    X(heal_mod_pct,           CArray)                                                              \
    X(anomaly_conversion,     StdArray)                                                            \
    X(ability_levels,         CArray)                                                              \
    X(block_offstage_to_onstage, Scalar)                                                           \
    X(pet_death_notified,     CArray)                                                              \
    X(pet_defeat_reactions,   CArray) /* R12 死亡反应策略位（CleanupOnly 随槽转移）                 */ \
    X(extra_spirits,          CArray)                                                              \
    X(is_boss_challenge,      Scalar)                                                              \
    X(is_pvp_battle,          Scalar)                                                              \
    X(standby_initialized,    Scalar)                                                              \
    X(standby_pet_ids,        CArray)                                                              \
    X(standby_is_spirit_king, CArray)                                                              \
    X(standby_hp_consume_kit, CArray)                                                              \
    X(prev_on_stage_slot,     CArray)                                                              \
    X(prev_on_stage_elem,     CArray)                                                              \
    X(last_damage_actor,      CArray)                                                              \
    X(last_landed_hit,        CArray)                                                              \
    X(worn_equipment,         StdArray)                                                            \
    X(active_suits,           StdArray)                                                            \
    X(m_buffer,               Vector)                                                              \
    X(is_empty,               Scalar)                                                              \
    X(debug_step_mode,        Scalar)                                                              \
    X(breakpoints,            MapAny) /* unordered_set<int>（关联容器语义）                        */ \
    X(current_player_id_,     Scalar)                                                              \
    X(operation_log_,         String)                                                              \
    X(operation_collected,    StdArray)                                                            \
    X(first_submitted_side,   Scalar) /* 本窗口先交成的一方；随收集窗口复位，随克隆转移        */ \
    X(failed_attempts,        Scalar)                                                              \
    X(max_rounds,             Scalar)                                                              \
    X(finish_flag,            Scalar)                                                              \
    X(finish_alive_snapshot,  CArray)                                                              \
    X(settlement_treated_alive, CArray)                                                            \
    X(anomaly_rounds_frozen,  CArray)                                                              \
    X(host_side,              Scalar)                                                              \
    X(deferred_switch_slot,   CArray)                                                              \
    X(forced_expel_pending,   CArray)

// 字段计数 tripwire：表被意外缩减（合并丢行/漏登记）直接编译红。
// 下界 = P3-A 摘除两个装备汇总死字段后的 78 条（10 个内核组件 + 4 个登记为
// Component 的 COPY 字段 + 64 个值字段）；P1 后 80 条，本次只减去两条 StdArray。
// 2026-12-21 输入顺序线 +1（first_submitted_side）→ 79。input_mutex 是同步原语，
// 与 run_mutex 同类：不登记、不随克隆转移（副本各建各的）。
// 2026-12-28 R12 并入 +2（death_cleanup_effects 桶整桶拒绝、pet_defeat_reactions
// 策略位随槽转移）→ 81。
#define BC_COUNT_FIELD(name, kind) + 1
inline constexpr int kBattleCloneFieldCount = 0 BATTLE_CLONE_FIELDS(BC_COUNT_FIELD);
#undef BC_COUNT_FIELD
static_assert(kBattleCloneFieldCount >= 81,
              "BATTLE_CLONE_FIELDS 被缩减：新增/遗留字段未登记，克隆蓝图与漂移闸会漏字段");

// 表序号（= materialize 写序）：MUT 分段开关与哨兵测试用它按名跳过/断言对应条目。
enum class BattleCloneFieldOrdinal : int {
#define BC_ORDINAL_FIELD(name, kind) name,
    BATTLE_CLONE_FIELDS(BC_ORDINAL_FIELD)
#undef BC_ORDINAL_FIELD
};

// ── 测试专用 MUT 分段开关（漂移哨兵负例）────────────────────────────────────
// ordinal >= 0 时，materialize 跳过该序号条目的写入（其余照常）。生产路径恒 -1 =
// 零影响（每次写入只多一次 relaxed load + 比较）。由 scenario_battle_blueprint_drift
// 驱动：正例不设开关全量断言相等；负例逐条跳过并断言该字段**不再相等**。
void battle_clone_test_set_materialize_skip(int ordinal);

#endif  // SBS_BATTLE_CLONE_FIELDS_H
