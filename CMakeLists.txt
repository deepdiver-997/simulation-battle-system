cmake_minimum_required(VERSION 3.18)
project(SimulationBattleSystem LANGUAGES CXX)

if(POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW)
endif()

set(CMAKE_CXX_STANDARD 20)

# ⚠️ sanitizer 变体必须在**任何 target 创建之前**全局生效（2026-10-02 seed 88 教训）：
# add_compile_options 只影响其后创建的 target——放中部会让 sim_core 带着 ASan-OFF 的
# libc++（_LIBCPP_HAS_ASAN=0）与 ASan-ON 的插件混链，inline 拷贝经弱符号绑定随机
# 命中哪份，容器注解"一边毒化一边不解" → 幻影 container-overflow（向量状态全程
# 合法，fuzz 探针已证）。fuzz oracle 只认统一消毒下的真红。
if(SBS_FUZZ_SANITIZERS)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined
                        -fno-omit-frame-pointer -g -DSBS_FUZZ_AUDIT=1)
    add_link_options(-fsanitize=address,undefined)
endif()


set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(BUILD_SMOKE_TEST "Build smoke test executable" ON)
option(BUILD_TRAINING_CLI "Build training command-line client" ON)
option(BATTLE_FSM_VERBOSE_DEFAULT "Enable verbose FSM trace by default" OFF)

find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)
# 认证数据层：离线编码效果程序(JSON)加载器依赖 nlohmann::json（header-only）。
# 优先用仓库内置单头（third_party/nlohmann，MIT）：外部贡献者/CI/Windows 零系统依赖；
# 内置缺失时回退系统安装。
find_path(NLOHMANN_INCLUDE_DIR nlohmann/json.hpp
    PATHS ${CMAKE_CURRENT_SOURCE_DIR}/third_party NO_DEFAULT_PATH)
if(NOT NLOHMANN_INCLUDE_DIR)
    find_path(NLOHMANN_INCLUDE_DIR nlohmann/json.hpp)
endif()

# ── 引擎自有确定性 RNG（2026-10-25，决策 D13→D15）──────────────────────────
# 全工程源码级替换 std::rand/srand（sed 机械迁移），编为 SHARED：宿主 exe 与插件 DLL
# 进程内共享单一状态，对齐 macOS 单一 libc rand 语义。历史两方案退役：#define 强制头
# 被 libstdc++ <cstdlib> 的 #undef rand 击毙；-Wl,--wrap 是 GNU-ld 专属不满足社区多工具链。
# Mac 序列与 libc rand 实证全等（10 种子×1000 值），基线零变化。详见 include/utils/sbs_rand.h。
add_library(sbs_rand SHARED src/utils/sbs_rand.cpp)
set_target_properties(sbs_rand PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
target_include_directories(sbs_rand PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

set(SIM_CORE_SOURCES
    src/primitives/battle_primitives.cpp
    src/db/official_data_repository.cpp
    src/effects/effect.cpp
    src/effects/effect_meta.cpp
    src/effects/effect_unit.cpp
    src/effects/effect_unit_parser.cpp
    src/effects/effect_unit_loader.cpp
    src/effects/core_api.cpp
    src/effects/display_registry.cpp
    src/effects/timed_bucket.cpp
    src/effects/damage_pipeline.cpp
    src/effects/pink_damage_pipeline.cpp
    src/effects/common_trait.cpp
    src/entities/pet_factory.cpp
    src/entities/numerical-properties.cpp
    src/entities/elemental-attributes.cpp
    src/entities/skills.cpp
    src/entities/seer-robot.cpp
    src/entities/soul_mark_manager.cpp
    src/entities/suit_manager.cpp
    src/entities/suit.cpp
    src/fsm/battleContext.cpp
    src/fsm/battleFsm.cpp
    src/fsm/battle_clone.cpp
    src/fsm/chance_dispatch.cpp
    src/fsm/local_battle_control.cpp
    src/fsm/battle_mutate.cpp
    src/fsm/state_snapshot.cpp
    src/utils/dynamic_library.cpp
)

add_library(sim_core STATIC ${SIM_CORE_SOURCES})
target_include_directories(sim_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(sim_core PRIVATE ${NLOHMANN_INCLUDE_DIR})
target_link_libraries(sim_core
    PUBLIC
        SQLite::SQLite3
        Threads::Threads
        ${CMAKE_DL_LIBS}
        sbs_rand
)

if(BATTLE_FSM_VERBOSE_DEFAULT)
    target_compile_definitions(sim_core PUBLIC BATTLE_FSM_VERBOSE_DEFAULT=1)
endif()

# net 层：原生事件循环（macOS/BSD = kqueue，Linux = epoll，Windows = WSAPoll）+ 长度前缀成帧。
# 不依赖 Boost：原 asio 用法只有 accept / async_read_some / async_write / thread_pool::post，
# 自持一个 reactor 的维护成本远低于让整个项目背 Boost 依赖。
# Windows 走 WSAPoll 后端（M2 落地，决策 D5：readiness 语义天然贴合，IOCP 弃选）——
# net/server/training_cli 三平台同构。
set(SIM_NET_SOURCES
    src/net/poller_platform.cpp
    src/net/reactor.cpp
)
add_library(sim_net STATIC ${SIM_NET_SOURCES})
target_include_directories(sim_net PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sim_net PUBLIC Threads::Threads)
if(WIN32)
    # winsock2：reactor 的 socket 面 + WSAPoll 后端（M2）
    target_link_libraries(sim_net PUBLIC ws2_32)
endif()

# server 层：一对局一 Room（同时是 FSM 的 IControlBlock 实现）+ 每连接一 Session。
# 座位数决定 solo（一连接驱动双方）还是 pvp（两连接一局），对局层代码完全共用。
# 注意：不含 main.cpp —— 端到端测试会复用这份列表，两个 main 会冲突。
set(SIM_SERVER_SOURCES
    src/server/service.cpp
    src/server/room.cpp
    src/server/session.cpp
    src/server/battle_init.cpp
    src/server/legal_actions.cpp
    src/server/output_json.cpp
)
add_executable(sim_server src/server/main.cpp ${SIM_SERVER_SOURCES})
target_include_directories(sim_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${NLOHMANN_INCLUDE_DIR}
)
target_link_libraries(sim_server PRIVATE sim_core sim_net)

# net 层验证：成帧 / 并发回显 / 部分 IO / 背压 / 关闭语义 / 定时器 / fd 泄漏。
# test/ 是本地维护目录（.gitignore 排除），公开检出里不存在 → 用 EXISTS 守卫，
# 否则 add_executable 会因为源文件缺失在 configure 阶段直接失败。
# ⚠️ 测试本体是 POSIX 源码（fork/信号/自管道），Windows 上继续排除（M2 范围外）。
if(NOT WIN32 AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/test_net_reactor.cpp)
    add_executable(sim_net_test test/test_net_reactor.cpp)
    target_include_directories(sim_net_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(sim_net_test PRIVATE sim_net)
endif()

# 服务端端到端：真起 reactor + BattleService，真用 socket 打一局。
# 守的是"各层单测全绿、合起来不能用"那类问题（字节序、生命周期）。
# 复用 sim_server 的源文件（不是复制），保证测的就是线上那份实现。
# ⚠️ 测试本体是 POSIX 源码，Windows 上继续排除（M2 范围外）。
if(NOT WIN32 AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/test_server_e2e.cpp)
    add_executable(sim_server_e2e_test test/test_server_e2e.cpp ${SIM_SERVER_SOURCES})
    target_include_directories(sim_server_e2e_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${NLOHMANN_INCLUDE_DIR}
    )
    target_link_libraries(sim_server_e2e_test PRIVATE sim_core sim_net)
endif()

# 注意：sim_smoke_test 同样依赖 test/ 下的本地文件。原先这里没有 EXISTS 守卫，
# 而公开检出不含 test/ 目录 → 公开面 configure 会因"Cannot find source file: test/test.cpp" 失败。
if(BUILD_SMOKE_TEST AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/test.cpp)
    add_executable(sim_smoke_test test/test.cpp)
    target_include_directories(sim_smoke_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(sim_smoke_test PRIVATE sim_core)

    # 场景化对战测试：GLOB 自动发现 test/scenario/scenario_*.cpp，每个文件一个独立二进制。
    # 测试用例为本地维护（不入库），公开检出时此 GLOB 为空、不生成目标，不影响其余构建。
    file(GLOB SCENARIO_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/test/scenario/scenario_*.cpp)
    list(SORT SCENARIO_SOURCES)
    foreach(scenario_src IN LISTS SCENARIO_SOURCES)
        get_filename_component(scenario_name "${scenario_src}" NAME_WE)  # scenario_023_selfdestruct_legacy
        add_executable(sim_${scenario_name} "${scenario_src}")
        target_include_directories(sim_${scenario_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${NLOHMANN_INCLUDE_DIR}   # 场景按需 include src/server/*.cpp（JSON 解码复用）时需要
        )
        target_link_libraries(sim_${scenario_name} PRIVATE sim_core)
    endforeach()
endif()

# ── 公开示例包（examples/public，**随公开仓发布**）────────────────────────
# 目的：让第一次接触本引擎的人**不装官方数据库也能跑通一个完整闭环**——
# 手工装配精灵 → 挂自制魂印 → 驱动一回合 → 断言。示例不含任何官方机制实现，
# 也不依赖插件动态库（魂印程序用公开 API 直接注册）。
# 与上面 test/ 段不同：**无 EXISTS 守卫**，公开检出照编照跑。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/examples/public/demo_scenario.cpp)
    file(GLOB PUBLIC_EXAMPLE_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/public/*.cpp)
    list(SORT PUBLIC_EXAMPLE_SOURCES)
    foreach(example_src IN LISTS PUBLIC_EXAMPLE_SOURCES)
        get_filename_component(example_name "${example_src}" NAME_WE)
        add_executable(sim_${example_name} "${example_src}")
        target_include_directories(sim_${example_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/examples/public
            ${NLOHMANN_INCLUDE_DIR}
        )
        target_link_libraries(sim_${example_name} PRIVATE sim_core)
    endforeach()
    # 只给独立引擎构建注册测试，不把示例测试带入 add_subdirectory 的调用方。
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND TARGET sim_native_branch_regression)
        enable_testing()
        set(PUBLIC_TEST_RUNTIME "${CMAKE_CURRENT_BINARY_DIR}/public-test-runtime")
        file(MAKE_DIRECTORY "${PUBLIC_TEST_RUNTIME}")
        foreach(example IN ITEMS demo_scenario native_branch_demo native_branch_regression)
            add_test(NAME public_${example} COMMAND sim_${example})
            set_tests_properties(public_${example} PROPERTIES WORKING_DIRECTORY "${PUBLIC_TEST_RUNTIME}" TIMEOUT 30)
        endforeach()
    endif()
    message(STATUS "公开示例包：${PUBLIC_EXAMPLE_SOURCES}")
endif()

if(BUILD_TRAINING_CLI)
    # 命令行联调客户端：原生阻塞 socket，不再依赖 Boost（winsock 化已随 M2.5 落地）。
    add_executable(sim_training_cli tools/training_cli.cpp)
    target_include_directories(sim_training_cli PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${NLOHMANN_INCLUDE_DIR}
    )
    target_link_libraries(sim_training_cli PRIVATE sim_net Threads::Threads)
endif()

# ── 对战 fuzz（test/fuzz，本地维护目录 → EXISTS 守卫同 test/ 段）────────────
# 用法见 test/fuzz/README.md。⚠️ SBS_FUZZ_SANITIZERS 必须用在独立 build 目录：
# 插件 deploy 会把带 sanitizer 的 lib_1 拷进源码树 resources/*_lib/，普通 build
# 运行时会加载它 → 混用必崩（恢复方法见 README）。
option(SBS_FUZZ_SANITIZERS "Fuzz 构建变体：本目录所有目标加 ASan+UBSan" OFF)

# ── 效果 id 撞号审计（2026-10-22）────────────────────────────────────────
# 同 id 两处实现 = 后者**静默覆盖**前者（不报错、行为被无声改写）。实测事故：
#   · 魂印 id 221 的登场免疫被重复实现，early与授票来源不同，不能视为无害覆盖；
#   · 手写 id 1001/1002/1004/1005/1006 直接撞官方 effect_id 行 → 六只真实宠物误触发旧程序。
# 机制：注册宏带来源（文件:行）→ 宿主（sim_core，唯一账本）合并时比对 → registry
# 初始化末尾（所有插件flush完）统一出报告。插件不链接 sim_core，故账本只能在宿主侧。
# 默认拒绝新增撞号，仅放行备案次数内的存量；STRICT连存量也拒绝，并蕴含CHECK。
option(SBS_ID_COLLISION_CHECK "效果 id 撞号审计（注册来源采集 + 宿主侧比对）" ON)
option(SBS_ID_COLLISION_STRICT "撞号即失败（严格模式，门禁用）" OFF)

if(SBS_ID_COLLISION_CHECK)
    add_compile_definitions(SBS_ID_COLLISION_CHECK)
endif()
if(SBS_ID_COLLISION_STRICT)
    add_compile_definitions(SBS_ID_COLLISION_STRICT)
endif()

# 账本开关矩阵独立于sim_core编译，避免同进程混用不同inline定义；真实入口另测。
if(BUILD_SMOKE_TEST AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/test_id_collision.cpp)
    foreach(check_flag RANGE 0 1)
        foreach(strict_flag RANGE 0 1)
            set(audit_test sim_id_collision_check${check_flag}_strict${strict_flag})
            add_executable(${audit_test} test/test_id_collision.cpp)
            target_include_directories(${audit_test} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
            target_compile_definitions(${audit_test} PRIVATE
                SBS_ID_COLLISION_TEST_CHECK=${check_flag}
                SBS_ID_COLLISION_TEST_STRICT=${strict_flag})
        endforeach()
    endforeach()
endif()
if(BUILD_SMOKE_TEST AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/test_id_collision_registration.cpp)
    add_executable(sim_id_collision_registration test/test_id_collision_registration.cpp)
    target_link_libraries(sim_id_collision_registration PRIVATE sim_core)
endif()
if(BUILD_SMOKE_TEST AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/test_soul_clone_admission.cpp)
    add_executable(sim_soul_clone_admission test/test_soul_clone_admission.cpp)
    target_link_libraries(sim_soul_clone_admission PRIVATE sim_core)
    enable_testing()
    add_test(NAME public_soul_clone_admission COMMAND sim_soul_clone_admission)
endif()
if(BUILD_SMOKE_TEST AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/test_death_reaction_lanes.cpp)
    add_executable(sim_death_reaction_lanes test/test_death_reaction_lanes.cpp)
    target_link_libraries(sim_death_reaction_lanes PRIVATE sim_core)
    enable_testing()
    add_test(NAME public_death_reaction_lanes COMMAND sim_death_reaction_lanes)
endif()
if(BUILD_SMOKE_TEST AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/test_heal_modifier_rules.cpp)
    add_executable(sim_heal_modifier_rules test/test_heal_modifier_rules.cpp)
    target_link_libraries(sim_heal_modifier_rules PRIVATE sim_core)
    enable_testing()
    add_test(NAME public_heal_modifier_rules COMMAND sim_heal_modifier_rules)
endif()

# fuzz 夜跑工具链（POSIX alarm/SIGALRM/unsetenv）明确不移植 Windows（任务书既定口径），
# Windows 侧守卫跳过；test/ 是本地维护目录，公开检出不存在 → EXISTS 守卫同款语义。
if(NOT WIN32 AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test/fuzz/fuzz_battle.cpp)
    add_executable(sim_fuzz_battle
        test/fuzz/fuzz_battle.cpp
        src/server/legal_actions.cpp   # compute_legal_actions —— fuzz 驱动的合法动作源
    )
    target_include_directories(sim_fuzz_battle PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(sim_fuzz_battle PRIVATE sim_core sbs_rand)  # 生成、驱动和对局各用独立的 MINSTD 状态
endif()

# ── 插件段：源码为**本地维护**（.gitignore 排除，见 docs_local/多agent协作工作流.md），
#    公开检出里不存在 → **必须用 EXISTS 守卫**，否则 `add_library` 会因为源文件缺失在
#    configure 阶段直接失败（CLAUDE.md 的口径是"公开检出不影响构建"；上面 test/ 段同款）。
#
#    ⚠️ 守卫挑的判据是"**家族拆分后**才存在的文件"（2026-09-17 的 lib_1 单体拆分）：
#    只有"旧的单文件插件"的检出（如原仓库的 workspace —— 它只有 resources/*/lib_1.cpp 单体）
#    也会正确跳过整段，因为单文件登记与家族拆分登记互不兼容，套用哪一套都不对。
#    ⚠️ 不要只判 `resources/moves_lib/lib_1.cpp` 存在就进 —— 旧单体同名文件会让守卫误判。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/resources/moves_lib/stat_dispel.cpp
   AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/resources/soul_lib/legacy_guards.cpp
   AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/resources/suit_lib/lib_1.cpp)
# moves_plugin 按语义家族分文件（2026-09-17 从 lib_1.cpp 单体拆分；common.h 为共享助手）。
# 新增效果先选家族文件；跨家族的新助手进 common.h（inline）。
# 2026-09-26 起源文件 GLOB 化（CONFIGURE_DEPENDS）：新增 *.cpp 不再需要登记本文件——
# 各机制分支因此不再产生 CMakeLists 合并冲突（场景 GLOB 同款策略）。家族说明看各 cpp 头注释。
file(GLOB MOVES_PLUGIN_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/resources/moves_lib/*.cpp)
list(SORT MOVES_PLUGIN_SOURCES)
add_library(moves_plugin SHARED ${MOVES_PLUGIN_SOURCES})
target_include_directories(moves_plugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties(moves_plugin PROPERTIES
    OUTPUT_NAME "lib_1"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/moves_lib"
    # Windows：DLL 是 RUNTIME 产物（且 MinGW DLL 带 lib 前缀 → liblib_1.dll）、import library
    # 走 ARCHIVE——LIBRARY_OUTPUT_DIRECTORY 只在 macOS/Linux 生效，不补这两行三插件在 build 根撞号
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/moves_lib"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/moves_lib"
)

# soul_plugin 按机制家族分文件（2026-09-17 从 lib_1.cpp 单体拆分；common.h 为共享助手）。
# 新增魂印先选家族文件；跨家族的新助手进 common.h（inline）。
# 拆分不变式：SOUL_MARK + SOUL_PROGRAM 注册总数只增不改，全量场景回归守护。
# 2026-09-26 起源文件 GLOB 化（同 moves_plugin）——新增 *.cpp 免登记、合并零冲突。
file(GLOB SOUL_PLUGIN_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/resources/soul_lib/*.cpp)
list(SORT SOUL_PLUGIN_SOURCES)
add_library(soul_plugin SHARED ${SOUL_PLUGIN_SOURCES})
target_include_directories(soul_plugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties(soul_plugin PROPERTIES
    OUTPUT_NAME "lib_1"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/soul_lib"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/soul_lib"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/soul_lib"
)

# ⚠️ 把插件部署到源码目录 —— **必须是 ALL 自定义 target，不能用 POST_BUILD**。
#
# 运行时加载的是 `resources/<lib>/liblib_1.dylib`（`PetFactory::initialize_runtime_data`
# 里 `EffectFactory::getInstance("resources/moves_lib")`），而构建产物落在
# `build/plugins/<lib>/`。POST_BUILD 只在**该 target 重新链接**时才跑：
# 一旦 make 认为 .o 是最新的（改了头但 .cpp 没变、或源码与 .o 的 mtime 落在同一秒），
# 就不链接 → **不拷贝** → `resources/` 里那份停在旧版，**运行时加载旧代码**。
# 症状极具误导性：源码是对的、`build/plugins/` 下的是新的，唯独生效的是旧的；
# 更坏的情况是插件与 core 头不一致（字段偏移错位）→ 写进错误的字段、行为随机。
# 无输出的自定义 target **每次构建都执行**，所以部署永远跟得上。
add_custom_target(moves_plugin_deploy ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/resources/moves_lib"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:moves_plugin>" "${CMAKE_CURRENT_SOURCE_DIR}/resources/moves_lib/"
    DEPENDS moves_plugin
    COMMENT "部署 moves_plugin → resources/moves_lib/liblib_1.dylib"
)

add_custom_target(soul_plugin_deploy ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/resources/soul_lib"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:soul_plugin>" "${CMAKE_CURRENT_SOURCE_DIR}/resources/soul_lib/"
    DEPENDS soul_plugin
    COMMENT "部署 soul_plugin → resources/soul_lib/liblib_1.dylib"
)

# suit_plugin（套装线，2026-09-19）：套装效果动态库，入口符号 suit_plugin_register
# （独立于 moves/soul 的 plugin_register，见 include/plugin/suit_reg.h）。
# 加载方 SuitManager::getInstance("resources/suit_lib")（pet_factory.cpp 初始化）。
# 2026-09-26 GLOB 化（同 moves/soul）。
file(GLOB SUIT_PLUGIN_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/resources/suit_lib/*.cpp)
list(SORT SUIT_PLUGIN_SOURCES)
add_library(suit_plugin SHARED ${SUIT_PLUGIN_SOURCES})
target_include_directories(suit_plugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties(suit_plugin PROPERTIES
    OUTPUT_NAME "lib_1"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/suit_lib"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/suit_lib"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/suit_lib"
)

add_custom_target(suit_plugin_deploy ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/resources/suit_lib"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:suit_plugin>" "${CMAKE_CURRENT_SOURCE_DIR}/resources/suit_lib/"
    DEPENDS suit_plugin
    COMMENT "部署 suit_plugin → resources/suit_lib/liblib_1.dylib"
)

# 插件不链 sim_core，须各自链接 sbs_rand（进程共享单一 rand 状态，见 D15 注释）
target_link_libraries(moves_plugin PRIVATE sbs_rand)
target_link_libraries(soul_plugin PRIVATE sbs_rand)
target_link_libraries(suit_plugin PRIVATE sbs_rand)

# Opt-in baseline: use the plugins from this build directory without deploying them.
add_executable(sim_bench_battle EXCLUDE_FROM_ALL tools/bench_battle.cpp src/server/battle_init.cpp)
target_include_directories(sim_bench_battle PRIVATE ${NLOHMANN_INCLUDE_DIR})
target_link_libraries(sim_bench_battle PRIVATE sim_core)
add_dependencies(sim_bench_battle moves_plugin soul_plugin suit_plugin)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test/test_definition_cache.cpp")
    add_executable(sim_definition_cache_test test/test_definition_cache.cpp)
    target_link_libraries(sim_definition_cache_test PRIVATE sim_core)
endif()
endif()
