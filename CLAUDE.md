# CLAUDE.md — 回合制精灵对战模拟引擎架构地图

回合制精灵对战模拟引擎（C++20，状态机驱动）。本文件是架构地图：先看数据流建立整体感，再看各层职责。效果插件、场景测试与机制口径文档均随仓库维护（`private/docs_local/` 为内部任务/交接/口径深度文档）。

## 0. 一句话

**数据（SQLite）→ 组装层（精灵/技能对象）→ 效果内核（注册表 + 时点桶）→ FSM 逐时点驱动 → 效果执行并读写 BattleContext。**

每次修改前先确认改的是哪一层：数据层、组装层（entities）、内核层（effects/、primitives/）、调度层（fsm/）、还是插件层。

## 1. 构建与运行

```bash
cmake -B build
cmake --build build -j8
```

目标：`sim_server`（对战服务器，127.0.0.1:4399）、`sim_smoke_test`（冒烟）等，见 CMakeLists。

## 2. 分层职责

| 层 | 位置 | 职责 |
|----|------|------|
| 数据层 | SQLite + `src/db/` | 只读查询仓库，固定接口不开放任意 SQL |
| 组装层 | `include/entities/` | 精灵、技能、印记对象：静态数据 + 效果分支注册 |
| 内核层 | `include/effects/` `include/primitives/` | 效果生命周期、规则中心（免疫/盔/命中失效）、伤害管线、原语 |
| 调度层 | `include/fsm/` `src/fsm/` | FSM 按固定时点推进；进程内 `LocalBattleControl` 可选自动分支，普通 `Room` 不受影响 |
| 插件层 | 动态库（本地维护） | 效果实现，经 CoreApi 函数指针表与内核解耦，不链接内核符号 |

## 3. 设计原则

1. **机制是数据，不是 struct**：内核只提供少数固定注册表，新机制不改 FSM。
2. **时点是固定的语义节点**：效果只决定在哪个时点注册，不决定时点存在性。
3. **本体/视图分离**：能力等级等状态区分 pet 本体与回合内视图，公式读视图。
4. **插件与内核 ABI 同版**：插件经 CoreApi 调用原语；装载时核对 `abi_version` 和 `sizeof(CoreApi)`。当前插件 ABI 为 v17（版本史见 `include/plugin/core_api.h`），变更后需同版重建内核与插件，不与网络协议版本绑定。

## 4. 测试

场景化测试框架：每场景一个独立二进制（`test/scenario/`，CMake GLOB 自动发现）。进程内分支的无数据回归见[公开示例](examples/public/README.md)，构建后可用 `ctest --test-dir build --output-on-failure -R '^public_'` 执行。外部贡献规范见 `CONTRIBUTING.md`，效果实现主工作流见 `docs/07-工具与测试/效果实现指南.md`，CI 分类与引注规则见 `tools/ci/classify.sh`。

## 5. 文档导航（公开部分）

- `docs/00-组件导航/` — 按目录的组件导航表
- `docs/01-架构与设计/` — 架构评审、演进、并发模型，以及[对局克隆与随机回放](docs/01-架构与设计/对局克隆与随机回放.md)
- `docs/02-效果系统/效果系统内核设计.md` — 内核设计哲学
- `docs/07-工具与测试/` — 服务器协议与测试指南
- `PROVENANCE.md` — 与封存开发历史的延续关系说明

公开机制场景见 `test/scenario/`，库调用者可从 `examples/public/` 起步。内部采样、交接和未公开机制资料不随公开仓分发。

## 6. 夜跑（无人值守自取协议）

被要求"**开始夜跑**"（或继续夜跑/领任务）时：读
`private/docs_local/docs/05-任务清单/夜跑总入口.md` 并按其执行——看板自取（J/K/R 优先级）、
worktree 隔离、限流构建回归、finish 登记，不需要等人派活。
夜跑直接读取 `private/docs_local/` 的任务清单和交接。看板的 Git 提交写到这个独立私有库，不写到外层。
存放与发布规则见 [AGENTS.md：私有资料与公开发布](AGENTS.md#5-私有资料与公开发布)。
已有工作树和活动 SQLite 不会因设置 `SBS_PRIVATE_ROOT` 而自动重指。

## 7. 多 agent 并行工作区（agent-workspace-kit）

**任何 worktree（含单会话）一律 `private/tools/agents/new-worktree.sh <name>` 开在 `~/.agent-workspaces/workspaces/sbs-local/<name>`，不得建在仓库同级目录**（旧 `~/code/c++/project/agents/` 已退役为历史区）。多个 agent 并行时**必须**走 `private/tools/agents/`（上游母本 `~/.agent-parallel/`）：
worktree 生命周期、设备磁盘预算（全机一份账本 `~/.agent-workspaces/`，开工前强制
检查）、全局构建锁（`private/tools/agents/gate.sh` = .git/agents/build.lock + 全量门）、
无头派发（spawn.sh）。**开工作区/派发/收尾的命令与项目策略层**见
`private/tools/agents/README.md`；spawn 任务的起手式（必读文档、立单三查、号段 alloc、
db_at 行参、过门标准、fail-closed 红线）固化在 `private/tools/agents/task-template.md`。

资源上限与退出码契约：`0` 成功；`1/2` 编译/测试失败；`75` 构建锁等待超时；
`76` STOP 哨兵（人工刹车，`<hub>/.git/agents/STOP`）；`78` 磁盘预算不足。
无人值守时磁盘预算必须已人工设定（`budget.sh set`），且 agent 不 push、不动
主干分支、不删他人工作区——安全靠 fail-closed 机制，不靠祈祷。
