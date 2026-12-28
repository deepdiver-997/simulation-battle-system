#include <unordered_map>
#include <entities/soul_mark_manager.h>

#include <effects/display_registry.h>
#include <utils/registration_arbiter.h>
#include <entities/soul_mark.h>
#include <effects/continuousEffect.h>
#include <fsm/battleContext.h>
#include <utils/dynamic_library.h>
#include <plugin/plugin_interface.h>
#include <plugin/core_api.h>

#include <dirent.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <vector>

#if defined(_WIN32) || defined(_WIN64)
#endif

namespace {

#if defined(_WIN32) || defined(_WIN64)
bool has_dynamic_library_extension(const std::string& filename) {
    constexpr const char* kExt = ".dll";
    return filename.size() >= std::strlen(kExt)
        && filename.compare(filename.size() - std::strlen(kExt), std::strlen(kExt), kExt) == 0;
}
#elif defined(__APPLE__)
bool has_dynamic_library_extension(const std::string& filename) {
    constexpr std::array<const char*, 2> kExts = {".dylib", ".so"};
    for (const char* ext : kExts) {
        if (filename.size() >= std::strlen(ext)
            && filename.compare(filename.size() - std::strlen(ext), std::strlen(ext), ext) == 0) {
            return true;
        }
    }
    return false;
}
#else
bool has_dynamic_library_extension(const std::string& filename) {
    constexpr const char* kExt = ".so";
    return filename.size() >= std::strlen(kExt)
        && filename.compare(filename.size() - std::strlen(kExt), std::strlen(kExt), kExt) == 0;
}
#endif

} // namespace

SoulMarkManager& SoulMarkManager::getInstance(const std::string& lib_dir) {
    static SoulMarkManager instance;
    instance.ensureInitialized(lib_dir);
    return instance;
}

void SoulMarkManager::ensureInitialized(const std::string& lib_dir) {
    if (initialized_) {
        return;
    }

    std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
    // Double-check after acquiring write lock
    if (initialized_) {
        return;
    }

    if (lib_dir.empty()) {
        initialized_ = true;
        return;
    }

    // Collect libraries and their registration functions first (while holding lock)
    struct LibAndFn {
        DynamicLibrary lib;
        PluginRegisterFn reg_fn;
    };
    std::vector<LibAndFn> pending_libs;

#if defined(_WIN32) || defined(_WIN64)
    WIN32_FIND_DATAA find_data;
    std::string search_path = lib_dir + "\\*";
    HANDLE hFind = FindFirstFileA(search_path.c_str(), &find_data);

    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            std::string filename = find_data.cFileName;
            if (filename != "." && filename != "..") {
                if (!has_dynamic_library_extension(filename)) {
                    continue;
                }
                std::string full_path = lib_dir + "\\" + filename;
                DynamicLibrary lib(full_path);
                if (lib.isLoaded()) {
                    DLSymbol symbol = lib.getSymbol(kSoulMarkPluginInitFn);
                    if (symbol) {
                        pending_libs.push_back({std::move(lib), reinterpret_cast<PluginRegisterFn>(symbol)});
                    } else {
                        loaded_libraries_.push_back(std::move(lib));
                    }
                }
            }
        } while (FindNextFileA(hFind, &find_data));
        FindClose(hFind);
    }
#else
    DIR* dir = opendir(lib_dir.c_str());
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != nullptr) {
            std::string filename = entry->d_name;
            if (filename == "." || filename == "..") {
                continue;
            }
            if (!has_dynamic_library_extension(filename)) {
                continue;
            }
            std::string full_path = lib_dir + "/" + filename;
            DynamicLibrary lib(full_path);
            if (lib.isLoaded()) {
                DLSymbol symbol = lib.getSymbol(kSoulMarkPluginInitFn);
                if (symbol) {
                    pending_libs.push_back({std::move(lib), reinterpret_cast<PluginRegisterFn>(symbol)});
                } else {
                    loaded_libraries_.push_back(std::move(lib));
                }
            }
        }
        closedir(dir);
    }
#endif

    // Release lock before calling registration callbacks to avoid deadlock
    write_lock.unlock();

    // Now call registration functions (no locks held)
    for (auto& lib_fn : pending_libs) {
        PluginInitApi init{this, &core_api()};
        lib_fn.reg_fn(&init);
        loaded_libraries_.push_back(std::move(lib_fn.lib));
    }

    // Re-acquire lock to set initialized flag
    write_lock.lock();
    initialized_ = true;
}

void SoulMarkManager::loadFromDynamicLibraries(const std::string& lib_dir) {
    // Scan directory for dynamic libraries and load them
#if defined(_WIN32) || defined(_WIN64)
    WIN32_FIND_DATAA find_data;
    std::string search_path = lib_dir + "\\*";
    HANDLE hFind = FindFirstFileA(search_path.c_str(), &find_data);

    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            std::string filename = find_data.cFileName;
            if (filename != "." && filename != "..") {
                if (!has_dynamic_library_extension(filename)) {
                    continue;
                }
                std::string full_path = lib_dir + "\\" + filename;
                DynamicLibrary lib(full_path);
                if (lib.isLoaded()) {
                    // Try to get the plugin registration function
                    DLSymbol symbol = lib.getSymbol(kSoulMarkPluginInitFn);
                    if (symbol) {
                        auto register_fn = reinterpret_cast<PluginRegisterFn>(symbol);
                        PluginInitApi init{this, &core_api()};
                        register_fn(&init);  // Pass registry + core 函数指针
                    }
                    // Keep library loaded by moving into our vector
                    loaded_libraries_.push_back(std::move(lib));
                }
            }
        } while (FindNextFileA(hFind, &find_data));
        FindClose(hFind);
    }
#else
    DIR* dir = opendir(lib_dir.c_str());
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != nullptr) {
            std::string filename = entry->d_name;
            if (filename == "." || filename == "..") {
                continue;
            }
            if (!has_dynamic_library_extension(filename)) {
                continue;
            }
            std::string full_path = lib_dir + "/" + filename;
            DynamicLibrary lib(full_path);
            if (lib.isLoaded()) {
                // Try to get the plugin registration function
                DLSymbol symbol = lib.getSymbol(kSoulMarkPluginInitFn);
                if (symbol) {
                    auto register_fn = reinterpret_cast<PluginRegisterFn>(symbol);
                    PluginInitApi init{this, &core_api()};
                    register_fn(&init);  // Pass registry + core 函数指针
                }
                // Keep library loaded by moving into our vector
                loaded_libraries_.push_back(std::move(lib));
            }
        }
        closedir(dir);
    }
#endif
}

EffectFn SoulMarkManager::getEffectFunc(int soulmarkId) {
    {
        std::shared_lock<std::shared_mutex> read_lock(cache_mutex_);
        auto it = effect_cache_.find(soulmarkId);
        if (it != effect_cache_.end()) {
            return it->second.fn;
        }
    }
    // Not found, return noop
    return &SoulMarkManager::noop_effect;
}

void SoulMarkManager::registerEffect(int soulmarkId, EffectFn effect,
                                      const std::string& source) {
    id_collision::instance().record(id_collision::Category::SoulMarkEffect, soulmarkId,
        source.empty() ? "SoulMarkManager::registerEffect [manual]" : source);
    std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
    auto it = effect_cache_.find(soulmarkId);
    if (it == effect_cache_.end()) {
        effect_cache_.emplace(soulmarkId, SoulFnRegistration{effect, source});
    } else if (effect == nullptr) {
        it->second = SoulFnRegistration{nullptr, {}};   // 显式注销（语义见 registration_arbiter.h）
    } else if (it->second.fn == nullptr
               || registration_arbiter::should_replace(it->second.source, source)) {
        it->second = SoulFnRegistration{effect, source};   // 撞号仲裁，见 registration_arbiter.h
    }
}

void SoulMarkManager::registerSoulMark(int soulmark_id, EffectFn effect_fn,
                                        const std::string& source) {
    // 单效果的全部入口统一在 registerEffect 记账，避免转发重复计数。
    // effect_cache_ 与 program_cache_ 是独立的表，同号各注册一次不算冲突。
    registerEffect(soulmark_id, effect_fn, source);
}

namespace {
bool is_permanent_stage_program(const std::vector<SoulMarkNodeRef>& nodes) {
    if (nodes.size() != 1) return false;
    const auto& node = nodes.front();
    return node.effect_fn && node.trigger_state == State::BATTLE_ROUND_START &&
           node.scope == SoulScope::STAGE && !node.once && !node.early &&
           !node.boss_invalid && node.duration_rounds == 0;
}
} // namespace

void SoulMarkManager::registerSoulMarkProgram(int soulmark_id,
                                              const std::vector<SoulMarkNodeRef>& nodes,
                                              const std::string& source) {
    register_program(soulmark_id, 0, -1, nodes, source);
}

void SoulMarkManager::registerAuditedSoulMarkProgram(int soulmark_id, int monster_id,
                                                     int db_arg_count,
                                                     const std::vector<SoulMarkNodeRef>& nodes,
                                                     const std::string& source) {
    register_program(soulmark_id, monster_id, db_arg_count, nodes, source);
}

void SoulMarkManager::register_program(int id, int monster_id, int db_arg_count,
                                       const std::vector<SoulMarkNodeRef>& nodes,
                                       const std::string& source) {
    id_collision::instance().record(id_collision::Category::SoulMarkProgram, id, source);
    std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
    SoulProgramRegistration registration{nodes};
    if (id > 0 && monster_id > 0 && db_arg_count >= 0 &&
        is_permanent_stage_program(nodes) && next_audit_generation_ != 0) {
        registration.audited_monster_id = monster_id;
        registration.audited_db_arg_count = db_arg_count;
        registration.audit_generation = next_audit_generation_++;
    }
    program_cache_.insert_or_assign(id, std::move(registration));
}

void SoulMarkManager::loadSoulMarkProgram(int id, std::vector<SoulMarkNodeRef>& nodes,
                                          std::uint64_t& generation) const {
    std::shared_lock<std::shared_mutex> read_lock(cache_mutex_);
    const auto it = program_cache_.find(id);
    nodes = it == program_cache_.end() ? std::vector<SoulMarkNodeRef>{} : it->second.nodes;
    generation = it == program_cache_.end() ? 0 : it->second.audit_generation;
}

bool SoulMarkManager::is_clone_audited_program(int id, int monster_id, int db_arg_count,
                                               const std::vector<SoulMarkNodeRef>& nodes,
                                               std::uint64_t generation) const {
    if (generation == 0 || !is_permanent_stage_program(nodes)) return false;
    std::shared_lock<std::shared_mutex> read_lock(cache_mutex_);
    const auto it = program_cache_.find(id);
    if (it == program_cache_.end() || it->second.audit_generation != generation ||
        it->second.audited_monster_id != monster_id || it->second.audited_db_arg_count != db_arg_count ||
        it->second.nodes.front().effect_fn != nodes.front().effect_fn) return false;
    if (const auto hooks = hooks_cache_.find(id); hooks != hooks_cache_.end() &&
        (hooks->second.on_enter || hooks->second.on_exit)) return false;
    return std::none_of(pre_battle_patches_.begin(), pre_battle_patches_.end(),
                        [id](const auto& patch) { return patch.soulmark_id == id; });
}

void SoulMarkManager::registerSoulMarkHooks(int soulmark_id, const SoulMarkHooks& hooks,
                                             const std::string& source) {
    // id 撞号审计（2026-10-22）：钩子表按 id 覆盖语义 → 同 id 两处 = 后者盖前者。
    id_collision::instance().record(id_collision::Category::SoulMarkHook, soulmark_id,
                                    source);
    std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
    hooks_cache_[soulmark_id] = hooks;
}

const SoulMarkHooks* SoulMarkManager::getSoulMarkHooks(int soulmarkId) const {
    std::shared_lock<std::shared_mutex> read_lock(cache_mutex_);
    auto it = hooks_cache_.find(soulmarkId);
    if (it == hooks_cache_.end()) {
        return nullptr;
    }
    return &it->second;
}

void SoulMarkManager::registerSkillEffect(int effect_id, EffectFn effect_fn,
                                        const std::string& source) {
    // SoulMarkManager only handles soul marks, not skill effects
    // This is a no-op for soul mark manager
    (void)effect_id;
    (void)effect_fn;
    (void)source;
}

void SoulMarkManager::registerSoulMarks(
    const std::vector<std::pair<int, EffectFn>>& soulmarks) {
    for (const auto& [id, fn] : soulmarks) {
        registerEffect(id, fn, "SoulMarkManager::registerSoulMarks [batch]");
    }
}

void SoulMarkManager::registerSkillEffects(
    const std::vector<std::pair<int, EffectFn>>& effects) {
    // SoulMarkManager only handles soul marks, not skill effects
    (void)effects;
}

void SoulMarkManager::registerUnitAdmission(UnitAdmissionFn fn) {
    // soul_lib 走的是 SoulMarkManager 这个注册表实例；门本身是进程全局（effect_unit.cpp 存）。
    add_unit_admission(fn);
}

void SoulMarkManager::registerSoulMarkPreBattle(int soulmark_id, PreBattlePhase phase,
                                                PreBattlePatchFn fn,
                                                const std::string& source) {
    // soul_plugin 的 flush 落在本注册表（与魂印程序/钩子同一条通道）。保注册序。
    // id 撞号审计（2026-10-22）：补丁表是 vector（追加语义，不覆盖）——同 (魂印 id,
    // 时段) 出现两次 = **补丁被执行两次**。两个管理器各有各的 vector 但共用一条
    // 执行线（init_battle 各跑一次）→ 跨库同 id 同时段同样要报，故用同一类别。
    id_collision::instance().record(id_collision::Category::PreBattlePatch, soulmark_id,
                                    source, static_cast<int>(phase));
    std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
    pre_battle_patches_.push_back(PreBattlePatchEntry{soulmark_id, phase, fn, source});
}

void SoulMarkManager::registerStorageDisplay(const StorageDisplaySpec& spec) {
    display_reg::DisplayRegistry::instance().register_storage(spec);
}

void SoulMarkManager::registerMarkType(const MarkTypeSpec& spec) {
    display_reg::DisplayRegistry::instance().register_mark_type(spec);
}

void SoulMarkManager::registerCarryEffect(int effect_id, CarryEffectFn fn,
                                          const std::string& source) {
    // 转发：loadSkills 装槽只查 EffectFactory（见 header 注释）。
    // 撞号记账在**表主** EffectFactory 侧做——本管理器只是转发，两边都记会重复计数。
    EffectFactory::getInstance().registerCarryEffect(effect_id, fn, source);
}

void SoulMarkManager::run_pre_battle_patches(BattleContext* ctx, PreBattlePhase phase) {
    if (!ctx || pre_battle_patches_.empty()) {
        return;
    }
    // 先跑完全场快照段、再跑全场修改段（执行侧保证，见 EffectFactory::run_pre_battle_patches
    // 同名函数的注释——两份实现语义必须一致）。
    for (int side = 0; side < 2; ++side) {
        for (int slot = 0; slot < 6; ++slot) {
            const ElfPet& pet = ctx->seerRobot[side].elfPets[slot];
            if (pet.soulMark.id <= 0) {
                continue;
            }
            for (const PreBattlePatchEntry& entry : pre_battle_patches_) {
                if (entry.soulmark_id == pet.soulMark.id && entry.phase == phase) {
                    entry.fn(ctx, side, slot);
                }
            }
        }
    }
}

size_t SoulMarkManager::getLoadedLibraryCount() const {
    return loaded_libraries_.size();
}

std::vector<int> SoulMarkManager::registered_soulmark_ids() const {
    // 三条注册链的并集：单效果（effect_cache_）、程序（program_cache_）、钩子
    // （hooks_cache_）。战前补丁与钩子同源，未单列。覆盖率对账用（同
    // EffectFactory::registered_effect_ids）。
    std::shared_lock<std::shared_mutex> read_lock(cache_mutex_);
    std::vector<int> ids;
    ids.reserve(effect_cache_.size() + program_cache_.size() + hooks_cache_.size());
    for (const auto& entry : effect_cache_) {
        ids.push_back(entry.first);
    }
    for (const auto& entry : program_cache_) {
        ids.push_back(entry.first);
    }
    for (const auto& entry : hooks_cache_) {
        ids.push_back(entry.first);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

namespace {
// 绑定参与者到魂印 args：args[0]=owner, args[1]=1-owner，其余透传
// （魂印函数用 resolve_owner_from_args 读 args[0]）。
// 魂印效果 args 绑定约定（2026-09-20 定，击杀效果主体化所依赖）：
//   args[0] = own side、args[1] = enemy side、args[2] = **主体槽 host_slot**、
//   args[3..] = 魂印自带参数（DB args[2:] 原样跟在后面）。
// "主体" = 当前效果归属 pet：原注册主体=宿主；阿尔忒弥斯式副本（击杀效果获取）
// 注册时绑她的槽 → 同一份 EffectFn 以她为主体执行（"读当前效果归属 pet，
// 不写死原本魂印归属"）。payload 对"自身"的定位一律读 args[2]，禁止
// find_pet_with_soulmark（那找到的是魂印宿主）。
EffectArgs bind_soulmark_args(const EffectArgs& args, int owner, int host_slot) {
    // 一次预留到位：本函数每回合被每个魂印节点调用一次，逐次 push_back 会把小向量扩容 3–4 次。
    std::vector<int> merged;
    merged.reserve(3 + (args.owned_int_args.size() >= 2 ? args.owned_int_args.size() - 2 : 0));
    merged.push_back(owner);
    merged.push_back(1 - owner);
    merged.push_back(host_slot);
    if (args.owned_int_args.size() >= 2) {
        for (std::size_t i = 2; i < args.owned_int_args.size(); ++i) {
            merged.push_back(args.owned_int_args[i]);
        }
    }
    return EffectArgs(std::move(merged));
}

// ── 魂印节点核复用 ────────────────────────────────────────────────────────
// 更新器每回合重调 register_soul_effect：没有窗界的节点（duration_rounds<=0）每次造出的核
// 内容完全相同——Effect(id/priority/owner/left_round/logic/args) 与时点、owner、duration 都只取决于
// (魂印, 节点, 宿主槽)。核是不可变共享对象（P2），所以重注册不必每次 make_shared 一个新核，
// 拷贝上一回合同内容的节点即可：只搬核指针 + 逐实例元数据，注册回合等元数据各持一份。
// 命中前逐字段核对内容：魂印对象地址可能被别的对局复用，内容不同一律走原构造路径。
// 键取内容而非对象地址：魂印对象每局都是新造的，地址随分配而变；按（魂印 id, 节点, 施法方, 宿主槽）
// 做键，换局、换对象地址都能命中。
struct SoulNodeCacheKey {
    int mark_id;
    int node_idx;
    int owner;
    int host_slot;
    bool operator==(const SoulNodeCacheKey&) const = default;
};
struct SoulNodeCacheKeyHash {
    std::size_t operator()(const SoulNodeCacheKey& k) const {
        std::size_t h = static_cast<std::size_t>(k.mark_id);
        h = h * 1315423911u ^ static_cast<std::size_t>(k.node_idx) * 40503u;
        h = h * 1315423911u ^ static_cast<std::size_t>(k.owner) * 977u;
        return h * 1315423911u ^ static_cast<std::size_t>(k.host_slot) * 2654435761u;
    }
};
constexpr std::size_t kSoulNodeCacheLimit = 4096;   // 条目约 100 字节：每线程至多约 0.4 MB
thread_local std::unordered_map<SoulNodeCacheKey, ContinuousEffect, SoulNodeCacheKeyHash>
    t_soul_node_cache;

// 期望参数：[owner, 1-owner, host_slot] + 魂印 args[2:]（同 bind_soulmark_args 约定）。
bool same_soul_node_core(const ContinuousEffect& prev, int node_effect_id, const SoulMark& mark,
                         const SoulMarkNodeRef& node, int owner, int host_slot, int duration) {
    const Effect& e = *prev.getEffect();
    // Effect 的全部数据成员都在核对范围内：魂印节点的 Effect 是内联构造的，description 恒为空。
    if (e.id != node_effect_id || e.priority != 0 || e.owner != owner || e.left_round != -1 ||
        !e.description.empty() || e.logic != node.effect_fn || e.args.extra ||
        e.args.parsed_unit.program || e.args.parsed_unit.root_index != -1 || e.args.vec_count != 0 ||
        prev.getTriggerState() != node.trigger_state || prev.owner() != owner ||
        prev.getDurationRounds() != duration) {
        return false;
    }
    const auto& tail = mark.args.owned_int_args;
    const std::size_t tail_n = tail.size() >= 2 ? tail.size() - 2 : 0;
    if (e.args.int_count != static_cast<int>(3 + tail_n)) return false;
    return e.args.int_args[0] == owner && e.args.int_args[1] == 1 - owner &&
           e.args.int_args[2] == host_slot &&
           std::equal(tail.begin() + static_cast<std::ptrdiff_t>(tail.size() - tail_n), tail.end(),
                      e.args.int_args + 3);
}

// 更新器效果：回合首时点（更新器桶）刷新某个魂印的节点注册。
// args[0]=owner, args[1]=魂印 id。宿主通过 find_pet_with_soulmark 定位
// （每方同魂印唯一，见 docs/02-效果系统/魂印机制设计与精灵表现档案.md §1）。
// 宿主已阵亡/不存在 → 直接返回（该魂印不再提供效果）。
EffectResult soulmark_updater_refresh(BattleContext* ctx, const EffectArgs& args) {
    if (!ctx || !args.int_args || args.int_count < 2) {
        return EffectResult::kOk;
    }
    const int owner = args.int_args[0];
    const int mark_id = args.int_args[1];
    if (owner < 0 || owner > 1 || mark_id <= 0) {
        return EffectResult::kOk;
    }
    const int slot = ctx->find_pet_with_soulmark(owner, mark_id);
    if (slot < 0) {
        return EffectResult::kOk;  // 宿主阵亡 → 停止刷新
    }
    ElfPet& host = ctx->seerRobot[owner].elfPets[slot];
    host.soulMark.register_soul_effect(ctx, owner, /*owner_on_stage=*/slot == ctx->on_stage[owner],
                                       /*host_slot=*/slot);
    return EffectResult::kOk;
}
} // namespace

bool SoulMark::is_clone_audited(int holder_monster_id) const {
    return clone_audit_generation_ != 0 && holder_monster_id > 0 && monster_id == holder_monster_id &&
           has_program_ && !effect && !hooks_.on_enter && !hooks_.on_exit && window_anchor_round_.empty() &&
           SoulMarkManager::getInstance().is_clone_audited_program(id, monster_id, args.int_count,
                                                                   program_, clone_audit_generation_) &&
           !EffectFactory::has_soulmark_pre_battle_patch(id);
}

bool SoulMark::is_standard_updater(EffectFn fn) {
    return fn == &soulmark_updater_refresh;
}

// SoulMark::register_updater — 在更新器桶登记"每回合刷新本魂印节点"的对象。
// 只在程序链路登记（单效果链路无 once 节点，不需要刷新）。
// 条目挂在 State::BATTLE_ROUND_COMPLETION 这个 key 下，由 FSM 在回合边界执行整个桶。
void SoulMark::register_updater(BattleContext* context, int owner) {
    if (!context || owner < 0 || owner > 1 || !has_program_) {
        return;
    }
    Effect wrapper(id, 0, owner, /*left_round=*/-1,
                   EffectArgs(std::vector<int>{owner, id}), &soulmark_updater_refresh);
    ContinuousEffect ce(std::move(wrapper), State::BATTLE_ROUND_COMPLETION, owner,
                        /*duration=*/-1, context->roundCount);
    ce.source_id_ = id;   // 同源去重：同魂印重复登记只保留一份
    ce.scope_ = EffectScope::TEAM;  // 随魂印存活，不随上下场作废
    context->updater_effects.register_effect(State::BATTLE_ROUND_COMPLETION, owner,
                                             std::move(ce), context->round_effect_valid_id[owner]);
}

// SoulMark::activate_soul_mark — 登场激活（战斗开始 OPERATION_ENTER_EXIT_STAGE / 切换上场）。
// ① 注册符合作用域的节点到各自时点桶（STAGE 需 owner_on_stage；ROSTER 恒注册）；
// ② 立即执行 early 信号节点（如 2260 的 ignore_pp/force_execute_on_pp0 须在选择前置位）。
// 每回合的 once 刷新由**更新器桶**在回合首时点重调 register_soul_effect 完成（不经过本方法，
// 故不会重复触发 early/on_enter）。
void SoulMark::activate_soul_mark(BattleContext* context, int owner, bool owner_on_stage,
                                  int host_slot) {
    if (!context || owner < 0 || owner > 1) {
        return;
    }
    // 两条链路都要注册进桶：
    //   程序链路 → 各节点按 trigger_state/scope 注册；
    //   单效果链路（旧）→ 注册到 BATTLE_ROUND_START 每回合执行（原先这一步靠 FSM 的
    //     ROUND_START 循环补，该循环已删除——注册必须在这里完成，否则旧链路魂印不会进桶）。
    register_soul_effect(context, owner, owner_on_stage, host_slot);

    if (has_program_) {
        for (const auto& node : program_) {
            // boss 挑战对局：boss_invalid 节点不注册不执行（"boss有效"线 2026-09-26）。
            if (node.boss_invalid && context->is_boss_challenge) {
                continue;
            }
            // early 信号节点同样受 scope 约束：STAGE 节点只在宿主上场时置位，
            // 否则场下的魂印会把自己的信号（如 2260 的 ignore_pp）错误地施加给场上精灵。
            const bool scope_live = (node.scope == SoulScope::ROSTER) || owner_on_stage;
            if (node.early && node.effect_fn && scope_live) {
                node.effect_fn(context, bind_soulmark_args(args, owner, host_slot));
            }
        }
        if (hooks_.on_enter) {
            hooks_.on_enter(context, owner);
        }
        return;
    }
    if (!effect) {
        return;
    }
    // 单效果链路：除了注册到桶，还立即执行一次（保持原 activate 语义——战斗开始即生效）。
    effect(context, bind_soulmark_args(args, owner, host_slot));
}

// SoulMark::retrigger_entrance — 重触发登场行为（只执行、不重注册）。
// 与 activate_soul_mark 的分工：这里**不**调 register_soul_effect（桶内节点还在，
// STAGE 节点的 epoch 未失效就说明宿主仍在场）——只重放"登场时做了什么"：
// early 信号节点 + on_enter 钩子，全部以 (owner, host_slot) 为主体绑定。
// 调用方（莫塔里安式"击败对手时重新触发自身登场时效果"）经 CoreApi::retrigger_entrance 进来。
void SoulMark::retrigger_entrance(BattleContext* context, int owner, int host_slot) {
    if (!context || owner < 0 || owner > 1 || host_slot < 0 || host_slot > 5) {
        return;
    }
    if (!has_program_) {
        return;  // 单效果链路没有"登场行为"概念（其效果是每回合注册执行的）
    }
    const bool owner_on_stage = context->on_stage[owner] == host_slot;
    for (const auto& node : program_) {
        if (node.boss_invalid && context->is_boss_challenge) {
            continue;
        }
        const bool scope_live = (node.scope == SoulScope::ROSTER) || owner_on_stage;
        if (node.early && node.effect_fn && scope_live) {
            node.effect_fn(context, bind_soulmark_args(args, owner, host_slot));
        }
    }
    if (hooks_.on_enter) {
        hooks_.on_enter(context, owner);
    }
}

// SoulMark::deactivate_soul_mark — 离场/阵亡。
// 只负责调用 on_exit 钩子做"桶外状态"的额外清理（如薇尔诗 2513 的全局抑制标记）。
// 效果桶内的条目由调用方 invalidate_on_stage_effects 递增 epoch 作废（O(1)，无需遍历）。
void SoulMark::deactivate_soul_mark(BattleContext* context, int owner) {
    if (!context || owner < 0 || owner > 1) {
        return;
    }
    // T6 窗界锚点清空（2026-10-21）：离场即结束本次上场的窗——再上场按新锚重开窗
    //（"登场获得，持续N回合"族语义）；duration_rounds=0 的节点本就不进账本。
    window_anchor_round_.clear();
    if (hooks_.on_exit) {
        hooks_.on_exit(context, owner);
    }
}

// SoulMark::register_soul_effect — 注册魂印效果链（登场时 + 更新器每回合刷新时调用）。
// 程序链路：每个节点按 trigger_state 注册进魂印桶（source_id=魂印 id 同源去重、
//   once 节点带 once_=回合限一次）。scope 决定注册条件与作废语义：
//     STAGE  → 仅 owner_on_stage 时注册；ContinuousEffect::scope_ = ON_STAGE（离场 epoch 作废）
//     ROSTER → 无条件注册；ContinuousEffect::scope_ = TEAM（跨切换保留，断回合也不作废）
// 单效果链路（旧）：effect 包成 ContinuousEffect 注册到 BATTLE_ROUND_START（恒收）。
void SoulMark::register_soul_effect(BattleContext* context, int owner, bool owner_on_stage,
                                    int host_slot) {
    if (!context || owner < 0 || owner > 1) {
        return;
    }
    if (has_program_) {
        for (std::size_t node_idx = 0; node_idx < program_.size(); ++node_idx) {
            const SoulMarkNodeRef& node = program_[node_idx];
            if (!node.effect_fn) {
                continue;
            }
            // boss 挑战对局：boss_invalid 节点不进时点桶（守卫放在集中注册口——
            // 更新器每回合重注册同样经过这里，一次覆盖全部路径）。
            if (node.boss_invalid && context->is_boss_challenge) {
                continue;
            }
            const bool is_roster = (node.scope == SoulScope::ROSTER);
            if (!is_roster && !owner_on_stage) {
                continue;  // STAGE 节点：宿主不在场则不注册
            }
            // T6 一等公民窗界（2026-10-21）：duration_rounds>0 的节点按锚点记账——
            // 首注册记锚（本次上场首回合），重注册携带剩余回合（复用 ContinuousEffect
            // expiry：expires 当 currentRound - registered >= duration，锚点式剩余自洽），
            // 窗过期后更新器跳过（病灶：原先永久 duration=-1 每回合重注册 = 无限续窗）。
            int node_duration = -1;
            if (node.duration_rounds > 0) {
                const auto anchor_it =
                    window_anchor_round_.find(static_cast<int>(node_idx));
                const int anchor = (anchor_it != window_anchor_round_.end())
                                       ? anchor_it->second
                                       : context->roundCount;
                if (anchor_it == window_anchor_round_.end()) {
                    window_anchor_round_.emplace(static_cast<int>(node_idx), anchor);
                }
                const int remaining = anchor + node.duration_rounds - context->roundCount;
                if (remaining <= 0) {
                    continue;   // 窗已过：跳过重注册
                }
                node_duration = remaining;
            }
            // ⚠️ effect_id 必须**逐节点不同**：桶 key = (source_id << 32) | effect_id，
            //    同魂印的节点若共用 id，则**同一 State 上的两个节点互相覆盖**（后注册顶掉
            //    先注册 → 前者永不执行）。旧规避是"节点放不同 State"（CLAUDE.md §5.3），
            //    这里改成 id*100+节点序号：同 State 多节点各占一条，且每回合更新器重注册
            //    仍命中同一 key（幂等刷新，不追加）。mark id 在日志里仍可读（如 103800/103801）。
            const int node_effect_id = id * 100 + static_cast<int>(node_idx);
            std::optional<ContinuousEffect> ce;
            // 无窗界节点：先查同内容核缓存，命中则复用上次的核（不再新建核与参数向量）。
            const SoulNodeCacheKey key{id, static_cast<int>(node_idx), owner, host_slot};
            if (node_duration < 0) {
                auto found = t_soul_node_cache.find(key);
                if (found != t_soul_node_cache.end() &&
                    same_soul_node_core(found->second, node_effect_id, *this, node, owner, host_slot,
                                        node_duration)) {
                    ContinuousEffect fresh = found->second;   // 共享核 + 复制元数据
                    fresh.registered_round_ = context->roundCount;
                    ce = std::move(fresh);
                }
            }
            if (!ce) {
                Effect wrapper(node_effect_id, 0, owner, /*left_round=*/-1,
                               bind_soulmark_args(args, owner, host_slot), node.effect_fn);
                ce = ContinuousEffect(std::move(wrapper), node.trigger_state, owner, node_duration,
                                      context->roundCount);
                if (node_duration < 0) {
                    if (t_soul_node_cache.size() >= kSoulNodeCacheLimit) t_soul_node_cache.clear();
                    t_soul_node_cache.insert_or_assign(key, *ce);
                }
            }
            ce->source_id_ = id;
            // ROSTER → TEAM：跨切换保留且不被断回合作废（常驻效果的语义）
            ce->scope_ = is_roster ? EffectScope::TEAM : EffectScope::ON_STAGE;
            ce->once_ = node.once;
            context->register_soulmark_effect(node.trigger_state, owner, std::move(*ce));
        }
        return;
    }
    if (!effect) {
        return;
    }
    Effect wrapper(id, 0, owner, /*left_round=*/-1, bind_soulmark_args(args, owner, host_slot), effect);
    ContinuousEffect ce(std::move(wrapper), State::BATTLE_ROUND_START, owner, /*duration=*/-1,
                        context->roundCount);
    ce.source_id_ = id;
    ce.scope_ = EffectScope::ON_STAGE;
    context->register_soulmark_effect(State::BATTLE_ROUND_START, owner, std::move(ce));
}
