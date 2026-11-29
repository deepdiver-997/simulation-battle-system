# examples/public —— 公开示例包（免数据库、可直接运行）

> 目标：让你**不装任何官方数据**也能在本仓公开检出上跑通一个完整闭环：
> 手工装配精灵 → 挂一个自己写的魂印 → 驱动一个回合 → 断言结果。

## 快速开始

```bash
cmake -S . -B build
cmake --build build -j8 --target sim_demo_scenario
./build/sim_demo_scenario
# 期望输出：examples/public demo PASS（断言 4 条）
```

无需数据库、无需插件动态库：示例里的技能与面板全部手工装配（`bare_pet.h`），
魂印程序用公开 API 直接注册（`demo_mark.h`）。

## 自动分支：只用公开控制器

```bash
cmake -S . -B build
cmake --build build -j8 --target sim_native_branch_demo
./build/sim_native_branch_demo

# 同时运行护盾对照、公开用法和自动分支契约回归
cmake --build build -j8 --target sim_demo_scenario sim_native_branch_demo sim_native_branch_regression
ctest --test-dir build --output-on-failure -R '^public_'
```

[`native_branch_demo.cpp`](native_branch_demo.cpp) 手造技能，通过 `EffectFactory::registerAuditedSkillEffect`
注册一个合成效果，并用 `ctx->choose_weighted(...)` 声明它的互斥结果。应用不必操作 RNG、
克隆或回放前缀。用 [`LocalBattleControl`](../../include/fsm/local_battle_control.h) 开局后：

```cpp
// id 是 start() 返回的对局 ID；先检查配置和 run 的报告。
const auto enabled = control.set_auto_branching(id);
if (!enabled) throw std::runtime_error(enabled.error);
const auto step = control.run(id, {0, BattleCloneAction::SelectSkill, 0});
if (step.report.stop == BattleChanceStop::Failed) {
    std::cerr << step.report.diagnostic << '\n';
} else if (step.report.stop == BattleChanceStop::BudgetExhausted) {
    std::cerr << "未展开的概率质量：" << step.report.pending_mass << '\n';
}
for (const auto& branch : step.branches) {
    const auto view = control.inspect(branch.id);  // 自有值，不是 BattleContext*。
    // 可以按 branch.id 继续 run() 或用 close() 放弃该分支。
}
```

一次 `run` 吃一份输入，停在下一次真实等待或终局；若换宠监听器在首包就抽签，
可能立刻得到几个都在等另一位输入的分支。无分裂的完成步骤保留原 ID；完整分裂以新 ID
替换父局；预算截止或失败保留父局，只列出已完成子局。权重是**本次输入根的条件概率质量**，
不跨回合累积，也不重新归一化。`dispatch_id` 只在本次派发有意义，下一次输入用 `branch.id`。
自动分支和镜像互斥；受管理的 ID 即使关闭自动枚举，也只能通过控制器使用，不开放裸
`context()`、手动 `clone()` 或 `mirror()`。
`inspect` 是进程内引擎快照，不是有信息隔离的玩家观察协议。

`registerAuditedSkillEffect` 要求调用方确认效果可独立重跑：参数自持，不修改外部共享状态，
也不保留原局指针。这是克隆许可，不是沙箱；若局内已有未审计组件，`run` 会报告拒绝。
回放只展开带语义位点的随机选择；明确声明为只采样的抽数不建边，检测到未分类抽数则使回放失败。用 CMake 源码集成时，
应用以 C++20 编译，通过 `add_subdirectory` 后链接 `sim_core`。不需要官方数据库文件或本机
插件，但 `sim_core` 仍有 SQLite 等构建和链接依赖。

## 目录

| 文件 | 作用 |
|---|---|
| `bare_pet.h` | 免数据库的技能/精灵装配（`skill_bare` / `pet_bare` / `party_of`） |
| `public_harness.h` | 最小对局驱动（`Battle` 类 + `check_eq` / `check_true` 断言） |
| `demo_mark.h` | **教学用示例魂印**（非官方机制）：登场时给自己加 10 点护盾 |
| `demo_scenario.cpp` | 同种子有盾/无盾对照，验证生成护盾、耗尽及恰好少扣 10 点体力 |
| `native_branch_demo.cpp` | 注册合成技能，开启自动分支并按 ID 继续 |
| `native_branch_regression.cpp` | 多回合分支隔离、终局与待输入并存、预算与失败后重试 |

## 怎么写你自己的第一个效果

1. **写效果函数**——签名固定：

   ```cpp
   EffectResult my_effect(BattleContext* ctx, const SoulNodeArgs& a) {
       // a.owner = 效果归属方（0/1）；a.opp = 对手；a.host_slot = 宿主槽
       // a.row = 官方行参（原序；缺失用 a.row_or(i, fallback)）
       return EffectResult::kOk;
   }
   ```

2. **声明节点**（时点 + 函数 + once + early + 作用域）：

   ```cpp
   SoulMarkManager::getInstance().registerSoulMarkProgram(
       90002,
       {SOUL_NODE(State::BATTLE_ROUND_START, &my_effect,
                  /*once=*/false, /*early=*/false, SoulScope::STAGE)});
   ```

   - `once=true`：本回合只跑一次（下回合重注册复位）；
   - `early=true`：**登场激活时立即执行一次**，且**同时**在该时点的桶里再执行一次
     → 同一个效果加两遍。`early` 只用于"必须在选择技能之前就位"的信号类效果
     （封技/必中旗标）。**"登场时做一次"用 `once=true` + `early=false`**；
   - `SoulScope::STAGE` = 只在宿主上场时生效；`ROSTER` = 宿主存活即生效（跨切换保留）。

3. **挂到精灵上**：`SoulMark(你的 id, "名字", "描述")` 塞进 `ElfPet` 的 `soul_mark` 位。

4. **断言**：用 `public_harness.h` 的 `check_eq` / `check_true`（失败即非零退出，可直接进 CI）。

## 内核 API 去哪找

- 效果与插件契约：`include/plugin/`（`plugin_interface.h` / `soul_node_args.h` / `core_api.h`）
- 原语（伤害/回血/护盾/异常/免疫…）：`include/primitives/battle_primitives.h`
- 事件面（可监听的事件清单）：`include/effects/event_center.h`
- 机制文档：`docs/02-效果系统/`（内核设计哲学、效果系统）、`docs/07-工具与测试/`（测试指南）
- 规则票（免疫/封技/穿透/无视…）：`include/effects/rule_center.h`

## 说明

- 本包**不含**任何官方魂印/技能实现，也不含内部机制文档与场景语料——
  官方效果实现层的开放路线见仓库 README「开放路线」。
- 示例魂印 id 用 9xxxx 段（官方 effect_id 空间在 1~3000 段），避免撞号。
- 官方效果文本可从公开数据库 dump（`tools/soul_effects_dump.py` 在 `tools/` 里），
  按文本自行实现即可。
