#include <entities/definition_cache.h>
#include <utils/sbs_rand.h>
#include <utils/registration_arbiter.h>
#include <effects/effect.h>

#include <effects/display_registry.h>
#include <fsm/battleContext.h>
#include <plugin/plugin_interface.h>
#include <plugin/core_api.h>

#include <cstdlib>
#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <mutex>
#include <shared_mutex>
#include <unordered_set>

#if defined(_WIN32) || defined(_WIN64)
    #include <windows.h>
#endif

#if !defined(_WIN32) && !defined(_WIN64)
    #include <dirent.h>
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
    constexpr std::array<const char*, 1> kExts = {".so"};
    for (const char* ext : kExts) {
        if (filename.size() >= std::strlen(ext)
            && filename.compare(filename.size() - std::strlen(ext), std::strlen(ext), ext) == 0) {
            return true;
        }
    }
    return false;
}
#endif

} // namespace

EffectFactory::EffectFactory() : initialized_(false) {
}

void EffectFactory::init() {
    // 效果现在从动态库加载，init()保持为空
    // 实际加载在 getInstance() 首次调用时通过 ensureInitialized() 完成
}

EffectFactory& EffectFactory::instance() {
    static EffectFactory registry;
    return registry;
}

EffectFactory& EffectFactory::getInstance(const std::string& lib_dir) {
    auto& registry = instance();
    registry.ensureInitialized(lib_dir);
    return registry;
}

void EffectFactory::ensureInitialized(const std::string& lib_dir) {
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
                    DLSymbol symbol = lib.getSymbol(kSkillPluginInitFn);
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
                DLSymbol symbol = lib.getSymbol(kSkillPluginInitFn);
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

void EffectFactory::loadFromDynamicLibraries(const std::string& lib_dir) {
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
                    DLSymbol symbol = lib.getSymbol(kSkillPluginInitFn);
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
                DLSymbol symbol = lib.getSymbol(kSkillPluginInitFn);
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

Effect EffectFactory::getEffect(int id, EffectArgs args) {
    EffectFn fn = nullptr;
    {
        std::shared_lock<std::shared_mutex> read_lock(cache_mutex_);
        auto it = effect_cache_.find(id);
        if (it != effect_cache_.end()) {
            fn = it->second.fn;
        }
    }

    // ★ **启动审计**：数据（moves.side_effect / effect_icon.effect_id）引用了某个 effect id，
    //   但插件里没有对应实现 → 这里原本是**静默**返回 fn == nullptr（调用方 `if (!effect.logic)
    //   continue;` 直接跳过），症状是"技能看起来生效了、其实什么都没有"。改成每次遇到新 id
    //   打一条到 stderr —— 把静默失效变成"开机就报"。同一个 id 只报一次，不刷屏。
    // ⚠️ 用 `std::cerr` 而不是日志设施：本函数在插件加载期的极早阶段可能被调用。
    if (fn == nullptr) {
        static std::mutex missing_mutex;
        static std::unordered_set<int> missing_reported;
        std::lock_guard<std::mutex> guard(missing_mutex);
        if (missing_reported.insert(id).second) {
            std::cerr << "[effect] 未注册的 effect id = " << id
                      << "（数据引用了它，但没有插件实现它）——效果将被静默跳过" << std::endl;
        }
    }
    Effect effect(id, 0, 0, 0, std::move(args), fn);
    return effect;
}

EffectPtr EffectFactory::createEffect(int id, EffectArgs args) {
    Effect effect = getEffect(id, std::move(args));
    if (effect.logic == nullptr) {
        return nullptr;
    }
    return std::make_shared<Effect>(effect);
}

bool EffectFactory::no_confilict(int id1, int id2) {
    if ((id1 == 0 && id2 == 1) || (id1 == 1 && id2 == 0)) {
        return false;
    }
    return true;
}

void EffectFactory::registerEffect(int effectId, EffectFn effect,
                                   const std::string& source) {
    register_effect(effectId, effect, source, BattleCallbackCopy::Unverified);
}

void EffectFactory::register_effect(int effect_id, EffectFn fn, const std::string& source,
                                    BattleCallbackCopy copy) {
    id_collision::instance().record(id_collision::Category::SkillEffect, effect_id,
        source.empty() ? "EffectFactory::registerEffect [manual]" : source);
    std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
    auto it = effect_cache_.find(effect_id);
    const EffectFnRegistration entry{fn, source, fn ? copy : BattleCallbackCopy::Unverified};
    if (it == effect_cache_.end()) {
        effect_cache_.emplace(effect_id, entry);
        definition_cache::invalidate();
    } else if (fn == nullptr) {
        // fn=nullptr = 显式运行期注销（7921 MissingMoves1470 模式；无条件生效），
        // 注销态条目接受任何非空注册接管——两分支覆盖注销/恢复双向。
        it->second = {};
        definition_cache::invalidate();
    } else if (it->second.fn == nullptr
               || registration_arbiter::should_replace(it->second.source, source)) {
        // 撞号仲裁：按 basename 稳定序保留现役实现，审计标记和函数一起替换。
        it->second = entry;
        definition_cache::invalidate();
    }
    // 仲裁落败方：已由 id_collision 记账，不覆盖现役实现
}

bool EffectFactory::is_clone_audited(const Effect& effect) {
    if (!effect.logic) return false;
    const auto& registry = instance();
    std::shared_lock<std::shared_mutex> lock(registry.cache_mutex_);
    const auto it = registry.effect_cache_.find(effect.id);
    return it != registry.effect_cache_.end() && it->second.fn == effect.logic &&
           it->second.copy == BattleCallbackCopy::Audited;
}

void EffectFactory::registerSoulMark(int soulmark_id, EffectFn effect_fn,
                                  const std::string& source) {
    // EffectFactory doesn't handle soul marks
    (void)soulmark_id;
    (void)effect_fn;
    (void)source;
}

void EffectFactory::registerSoulMarkProgram(
    int soulmark_id, const std::vector<SoulMarkNodeRef>& nodes,
    const std::string& source) {
    // EffectFactory doesn't handle soul marks（魂印程序归 SoulMarkManager）
    (void)soulmark_id;
    (void)nodes;
    (void)source;
}

void EffectFactory::registerSkillEffect(int effect_id, EffectFn effect_fn,
                                    const std::string& source) {
    register_effect(effect_id, effect_fn, source, BattleCallbackCopy::Unverified);
}

void EffectFactory::registerAuditedSkillEffect(int effect_id, EffectFn effect_fn,
                                              const std::string& source) {
    register_effect(effect_id, effect_fn, source, BattleCallbackCopy::Audited);
}

void EffectFactory::registerSoulMarks(
    const std::vector<std::pair<int, EffectFn>>& soulmarks) {
    // EffectFactory doesn't handle soul marks
    (void)soulmarks;
}

void EffectFactory::registerSkillEffects(
    const std::vector<std::pair<int, EffectFn>>& effects) {
    for (const auto& [id, fn] : effects) {
        registerEffect(id, fn, "EffectFactory::registerSkillEffects [batch]");
    }
}

void EffectFactory::registerStorageDisplay(const StorageDisplaySpec& spec) {
    display_reg::DisplayRegistry::instance().register_storage(spec);
}

void EffectFactory::registerMarkType(const MarkTypeSpec& spec) {
    display_reg::DisplayRegistry::instance().register_mark_type(spec);
}

void EffectFactory::registerUnitAdmission(UnitAdmissionFn fn) {
    // 单元准入门与 EffectFactory 的缓存无关，存进 effect_unit 的进程全局（读侧在那儿）。
    add_unit_admission(fn);
}

void EffectFactory::registerCarryEffect(int effect_id, CarryEffectFn fn,
                                        const std::string& source) {
    // 携带类效果与技能效果的运行时分流：本 map 只在 loadSkills 装槽时读（加载期），
    // 战斗执行期不再查（fn 已随 Skills 走），无热路径锁竞争。
    // id 撞号审计（2026-10-22）：该表按 id 覆盖语义 → 同 id 两处 = 后者盖前者。
    id_collision::instance().record(id_collision::Category::CarryEffect, effect_id,
                                    source);
    std::unique_lock<std::shared_mutex> lock(cache_mutex_);
    carry_effects_[effect_id] = fn;
    definition_cache::invalidate();
}

CarryEffectFn EffectFactory::find_carry_effect(int effect_id) const {
    std::shared_lock<std::shared_mutex> lock(cache_mutex_);
    const auto it = carry_effects_.find(effect_id);
    return it != carry_effects_.end() ? it->second : nullptr;
}

std::vector<int> EffectFactory::registered_effect_ids() const {
    // 两张注册表使用同一把读锁。
    std::shared_lock<std::shared_mutex> read_lock(cache_mutex_);
    std::vector<int> ids;
    ids.reserve(effect_cache_.size() + carry_effects_.size());
    for (const auto& entry : effect_cache_) {
        ids.push_back(entry.first);
    }
    for (const auto& entry : carry_effects_) {
        ids.push_back(entry.first);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

void EffectFactory::registerSoulMarkPreBattle(int soulmark_id, PreBattlePhase phase,
                                              PreBattlePatchFn fn,
                                              const std::string& source) {
    // id 撞号审计（2026-10-22）：补丁表是 vector（追加语义）——同 (魂印 id, 时段)
    // 出现两次 = 补丁被执行两次。与 SoulMarkManager 用同一类别 → 跨库同 id 同时段
    // 也会被报出（两个管理器的补丁共用一条执行线）。
    id_collision::instance().record(id_collision::Category::PreBattlePatch, soulmark_id,
                                    source, static_cast<int>(phase));
    std::unique_lock<std::shared_mutex> write_lock(cache_mutex_);
    pre_battle_patches_.push_back(PreBattlePatchEntry{soulmark_id, phase, fn, source});
}

bool EffectFactory::has_soulmark_pre_battle_patch(int id) {
    const auto& factory = instance();
    std::shared_lock<std::shared_mutex> read_lock(factory.cache_mutex_);
    return std::any_of(factory.pre_battle_patches_.begin(), factory.pre_battle_patches_.end(),
                       [id](const auto& patch) { return patch.soulmark_id == id; });
}

void EffectFactory::run_pre_battle_patches(BattleContext* ctx, PreBattlePhase phase) {
    if (!ctx || pre_battle_patches_.empty()) {
        return;
    }
    // 两个外层循环的顺序即语义：快照段要求"任何魂印面板修改之前"看到全部 12 只的
    // 原始面板——所以必须**先跑完全场快照段、再跑全场修改段**（不能按槽位逐只走完
    // 两段，否则先处理的精灵的修改段会污染后处理精灵的快照段）。
    // 同一槽位命中多条（同魂印多补丁）按注册序。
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

size_t EffectFactory::getLoadedLibraryCount() const {
    return loaded_libraries_.size();
}