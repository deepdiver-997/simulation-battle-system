#include <db/official_data_repository.h>
#include <db/definition_read_status.h>
#include <entities/definition_cache.h>

#include <db/type_audit.h>

#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <utility>
#include <iostream>

namespace official_data {

namespace {

thread_local bool* definition_read_complete = nullptr;

void mark_read_failed() noexcept {
    if (definition_read_complete) *definition_read_complete = false;
}

// 连接级查询互斥。一个 SQLite 连接同一时刻只能被一个线程使用：此前各查询方法直接在
// 共享连接上 prepare/step/finalize，多线程并发开局（带装备 / 药剂的对局）会在 sqlite 内部损坏堆
// 并段错误。所有查询都经过 Statement，故在这一个 RAII 口统一持锁。用递归锁：同线程内允许
// 一个语句存活期间再开另一个语句的查询。
std::recursive_mutex g_query_mutex;

class Statement {
public:
    Statement(sqlite3* db, const char* sql) : lock_(g_query_mutex) {
        if (!db || sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
            mark_read_failed();
        }
    }

    ~Statement() {
        if (stmt_) {
            sqlite3_finalize(stmt_);
        }
    }

    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    sqlite3_stmt* get() const { return stmt_; }
    int step() const {
        const int rc = sqlite3_step(stmt_);
        if (rc != SQLITE_ROW && rc != SQLITE_DONE) mark_read_failed();
        return rc;
    }
    explicit operator bool() const { return stmt_ != nullptr; }

private:
    // 声明在 stmt_ 之前：先构造、后析构——prepare / step / 列读取 / finalize 全部在锁内。
    std::unique_lock<std::recursive_mutex> lock_;
    sqlite3_stmt* stmt_ = nullptr;
};

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::vector<int> parse_int_list(const std::string& raw) {
    std::vector<int> values;
    std::istringstream iss(raw);
    int value = 0;
    while (iss >> value) {
        values.push_back(value);
    }
    return values;
}

// 解析官方 JSON 数组文本（如 "[5, 15, -1]"、"[]"）为 int 列表。
// 官方 moves.side_effect / side_effect_arg 是数组，C++ 侧做轻量解析。
std::vector<int> parse_json_int_array(const std::string& raw) {
    std::vector<int> values;
    std::size_t i = 0;
    const std::size_t n = raw.size();
    while (i < n) {
        const char ch = raw[i];
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            const bool negative = (ch == '-');
            if (negative) {
                ++i;
            }
            long long value = 0;   // 坑14：long 在 Windows 是 32 位，统一显式 64 位（值域实际小，纯卫生）
            bool any = false;
            while (i < n && std::isdigit(static_cast<unsigned char>(raw[i]))) {
                value = value * 10 + (raw[i] - '0');
                ++i;
                any = true;
            }
            if (any) {
                values.push_back(negative ? -static_cast<int>(value) : static_cast<int>(value));
            }
        } else {
            ++i;
        }
    }
    return values;
}

// 解析官方 JSON 字符串数组（如 "[\"grass\", \"fight\"]"）为字符串列表。
std::vector<std::string> parse_json_string_array(const std::string& raw) {
    std::vector<std::string> values;
    std::size_t i = 0;
    const std::size_t n = raw.size();
    while (i < n) {
        if (raw[i] == '"') {
            std::string token;
            ++i;
            while (i < n && raw[i] != '"') {
                token += raw[i];
                ++i;
            }
            values.push_back(std::move(token));
            if (i < n) {
                ++i;  // 跳过结尾引号
            }
        } else {
            ++i;
        }
    }
    return values;
}

std::string column_text(sqlite3_stmt* stmt, int column) {
    const unsigned char* text = sqlite3_column_text(stmt, column);
    return text ? reinterpret_cast<const char*>(text) : std::string{};
}

bool bind_int(sqlite3_stmt* stmt, int index, int value) {
    const bool ok = sqlite3_bind_int(stmt, index, value) == SQLITE_OK;
    if (!ok) mark_read_failed();
    return ok;
}

bool bind_text(sqlite3_stmt* stmt, int index, const std::string& value) {
    const bool ok = sqlite3_bind_text(stmt, index, value.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK;
    if (!ok) mark_read_failed();
    return ok;
}

std::optional<int> query_side_effect_arg_count(sqlite3* db, int effect_id) {
    Statement stmt(db, "SELECT arg_count FROM side_effect WHERE id = ?1");
    if (!stmt || !bind_int(stmt.get(), 1, effect_id)) {
        return std::nullopt;
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }
    return sqlite3_column_int(stmt.get(), 0);
}

void fill_effect_metadata(sqlite3* db, SkillEffectRecord& effect) {
    // 注意：新 Unity 库 effect_info 无 sp 列（旧 H5 遗留），查询只取实际存在的列，
    // 否则整个语句失败 → info 永远为空（2026-08-22 组合语法解析时发现）。
    Statement stmt(
        db,
        "SELECT args_num, info, param FROM effect_info WHERE id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, effect.effect_id)) {
        return;
    }
    if (stmt.step() != SQLITE_ROW) {
        return;
    }
    effect.effect_args_num = sqlite3_column_int(stmt.get(), 0);
    effect.info = column_text(stmt.get(), 1);
    effect.param = column_text(stmt.get(), 2);
}

std::vector<SkillEffectRecord> build_skill_effects(
    sqlite3* db,
    const std::string& side_effect_raw,
    const std::string& side_effect_arg_raw
) {
    const std::vector<int> effect_ids = parse_json_int_array(side_effect_raw);
    const std::vector<int> flat_args = parse_json_int_array(side_effect_arg_raw);
    std::vector<SkillEffectRecord> effects;
    effects.reserve(effect_ids.size());

    std::size_t arg_cursor = 0;
    for (int effect_id : effect_ids) {
        SkillEffectRecord effect;
        effect.effect_id = effect_id;
        fill_effect_metadata(db, effect);
        // 切片数 = side_effect.arg_count；**表缺行时**（神谕新效果段常见：2380/2428/2429、
        // 2425~2432 整段都没有行，2026-09-25 圣莫技能组发现）用 effect_info.args_num 兜底
        // ——否则切片长度算 0，尾部效果的参数整段饿死（带参技能效果静默 no-op）。
        // 两表都有行时以 side_effect 为准（口径存在既存不一致，如 118/596/1154，不可互换）。
        effect.arg_count = query_side_effect_arg_count(db, effect_id).value_or(effect.effect_args_num);

        if (effect.arg_count > 0) {
            const std::size_t end = std::min(flat_args.size(), arg_cursor + static_cast<std::size_t>(effect.arg_count));
            effect.args.assign(flat_args.begin() + static_cast<std::ptrdiff_t>(arg_cursor),
                               flat_args.begin() + static_cast<std::ptrdiff_t>(end));
            arg_cursor = end;
        }

        effects.push_back(std::move(effect));
    }

    return effects;
}

} // namespace

DefinitionReadStatus::DefinitionReadStatus() noexcept
    : previous_(std::exchange(definition_read_complete, &complete_)) {}

DefinitionReadStatus::~DefinitionReadStatus() {
    definition_read_complete = previous_;
    if (!complete_) mark_read_failed();
}

OfficialDataRepository::~OfficialDataRepository() {
    close();
}

bool OfficialDataRepository::open_read_only(const std::string& db_path) {
    std::cout << "db status: " << (db_ == nullptr) << std::endl;
    close();
    last_error_.clear();

    if (!std::filesystem::exists(db_path)) {
        last_error_ = "database file does not exist: " + db_path;
        return false;
    }

    sqlite3* connection = nullptr;
    const int rc = sqlite3_open_v2(db_path.c_str(), &connection, SQLITE_OPEN_READONLY, nullptr);
    if (rc != SQLITE_OK || !connection) {
        last_error_ = connection ? sqlite3_errmsg(connection) : "sqlite3_open_v2 failed";
        if (connection) {
            sqlite3_close(connection);
        }
        return false;
    }

    sqlite3_busy_timeout(connection, 1000);
    sqlite3_exec(connection, "PRAGMA query_only = ON", nullptr, nullptr, nullptr);

    db_ = connection;
    db_path_ = db_path;
    definition_cache::invalidate();
    return true;
}

void OfficialDataRepository::close() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
        definition_cache::invalidate();
    }
    db_path_.clear();
    type_components_cache_loaded_ = false;
    type_components_cache_.clear();
    // 连击规则缓存随连接生命周期清空（J326）——换库重开（如负测切临时库）后
    // load_combo_rules 重新装载，旧库规则不残留。
    combo_rules_loaded_ = false;
    combo_rules_ok_ = false;
    combo_rules_cache_.clear();
    // 选择期路由缓存随连接生命周期清空（J327）——语义同上。
    selection_routes_loaded_ = false;
    selection_routes_ok_ = false;
    selection_routes_cache_.clear();
}

std::optional<SkillRecord> OfficialDataRepository::load_skill(int move_id) const {
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT id, name, type_id, category, power, accuracy, COALESCE(priority, 0), "
        "COALESCE(max_pp, 0), COALESCE(must_hit, 0), COALESCE(crit_rate, 0), "
        "COALESCE(side_effect, ''), COALESCE(side_effect_arg, '') "
        "FROM moves WHERE id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, move_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }

    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    SkillRecord skill;
    skill.id = sqlite3_column_int(stmt.get(), 0);
    skill.name = column_text(stmt.get(), 1);
    skill.type_id = sqlite3_column_int(stmt.get(), 2);
    skill.category = sqlite3_column_int(stmt.get(), 3);
    skill.power = sqlite3_column_int(stmt.get(), 4);
    skill.accuracy = sqlite3_column_int(stmt.get(), 5);
    skill.priority = sqlite3_column_int(stmt.get(), 6);
    skill.max_pp = sqlite3_column_int(stmt.get(), 7);
    skill.must_hit = sqlite3_column_int(stmt.get(), 8);
    skill.crit_rate = sqlite3_column_int(stmt.get(), 9);
    skill.effects = build_skill_effects(db_, column_text(stmt.get(), 10), column_text(stmt.get(), 11));
    return skill;
}

std::vector<SkillEffectRecord> OfficialDataRepository::load_skill_effects(int move_id) const {
    const std::optional<SkillRecord> skill = load_skill(move_id);
    return skill ? skill->effects : std::vector<SkillEffectRecord>{};
}

std::optional<CustomProgramRecord> OfficialDataRepository::load_custom_program(int effect_id, int skill_id) const {
    // 认证数据层：查离线编码效果程序。effect_id/skill_id 传 -1 表示"不按该维过滤"；
    // 表空时返回 nullopt → 调用方走既有注册函数/parser 路径，行为不变。
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }
    Statement stmt(
        db_,
        "SELECT effect_id, skill_id, kind, name_zh, unit_json, memo "
        "FROM custom_effect_programs "
        // （skill_id=-1 = 通用模板, 适用于任意技能；否则=仅该技能）
        "WHERE (?1 = -1 OR effect_id = ?1) AND (?2 = -1 OR skill_id = -1 OR skill_id = ?2) "
        "LIMIT 1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, effect_id) || !bind_int(stmt.get(), 2, skill_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }
    CustomProgramRecord r;
    r.effect_id = sqlite3_column_int(stmt.get(), 0);
    r.skill_id = sqlite3_column_int(stmt.get(), 1);
    r.kind = column_text(stmt.get(), 2);
    r.name_zh = column_text(stmt.get(), 3);
    r.unit_json = column_text(stmt.get(), 4);
    r.memo = column_text(stmt.get(), 5);
    return r;
}

std::optional<CustomOverrideRecord> OfficialDataRepository::load_custom_override(int effect_id) const {
    // 认证数据层：查官方差异纠偏(此 effect 是否采用与官方不同的解释/处置)。
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }
    Statement stmt(
        db_,
        "SELECT effect_id, override_type, map_value, source_scope, rationale "
        "FROM custom_effect_overrides WHERE effect_id = ?1 LIMIT 1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, effect_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }
    CustomOverrideRecord r;
    r.effect_id = sqlite3_column_int(stmt.get(), 0);
    r.override_type = column_text(stmt.get(), 1);
    r.map_value = column_text(stmt.get(), 2);
    r.source_scope = column_text(stmt.get(), 3);
    r.rationale = column_text(stmt.get(), 4);
    return r;
}

std::vector<std::pair<int, std::string>> OfficialDataRepository::load_effect_window_overrides() const {
    std::vector<std::pair<int, std::string>> out;
    if (!db_) {
        return out;
    }
    Statement stmt(
        db_,
        "SELECT effect_id, map_value FROM custom_effect_overrides "
        "WHERE override_type = 'window' AND map_value IS NOT NULL"
    );
    if (!stmt) {
        last_error_ = sqlite3_errmsg(db_);
        return out;
    }
    while (stmt.step() == SQLITE_ROW) {
        out.emplace_back(sqlite3_column_int(stmt.get(), 0), column_text(stmt.get(), 1));
    }
    return out;
}

// ── 静态连击索引规则（J326，2026-11-05）────────────────────────────────
// 授权来源：数据刀清缴线（用户批方向）+ R4 计划 §2
//（docs_local/docs/05-任务清单/数据刀清缴线二批计划.md；内核+DB 授权单 J326，
// 唯一内核+DB 写者 a01-j326）。自 skills.cpp combo_arg_indices（13 case）与
// combo_fixed_range（1608/1609/1610 常量旁路）数据化迁移；种子与配套载体行参
// 见 tools/db_patches/j4/1608_combo_rules.sql。
bool OfficialDataRepository::load_combo_rules() const {
    // "查标记 → 装载 → 写结果" 整段持连接锁：Skills(int id) 不经定义缓存、不在全局加载锁里，
    // 多线程同时首次装载时，后来者会读到"已装载但结果未写完"的中间态而误判失败。
    const std::lock_guard load_lock(g_query_mutex);
    if (combo_rules_loaded_) {
        return combo_rules_ok_;
    }
    combo_rules_loaded_ = true;
    combo_rules_ok_ = false;
    combo_rules_cache_.clear();

    Statement stmt(
        db_,
        "SELECT effect_id, min_arg_index, max_arg_index, schema_version, evidence "
        "FROM custom_skill_combo_rules"
    );
    if (!stmt) {
        // prepare 失败最常见 = 表缺失＝旧库未打 j4 迁移补丁。**显式失败**，
        // 不静默当"无规则"（R4 §2.2：旧库未打补丁应报缺迁移，不留静默旁路）。
        last_error_ = std::string("custom_skill_combo_rules 不可查询（缺 j4 迁移补丁?）: ")
                      + sqlite3_errmsg(db_);
        return false;
    }
    std::unordered_map<int, ComboRuleRecord> rules;
    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        ComboRuleRecord rec;
        rec.effect_id = sqlite3_column_int(stmt.get(), 0);
        rec.min_arg_index = sqlite3_column_int(stmt.get(), 1);
        rec.max_arg_index = sqlite3_column_int(stmt.get(), 2);
        rec.schema_version = sqlite3_column_int(stmt.get(), 3);
        rec.evidence = column_text(stmt.get(), 4);
        if (rec.schema_version != kComboRulesSchemaVersion) {
            last_error_ = "custom_skill_combo_rules effect "
                          + std::to_string(rec.effect_id) + " schema_version="
                          + std::to_string(rec.schema_version) + " 不受支持（当前只认 "
                          + std::to_string(kComboRulesSchemaVersion) + "）";
            return false;
        }
        if (rec.min_arg_index < 0 || rec.max_arg_index < rec.min_arg_index) {
            last_error_ = "custom_skill_combo_rules effect " + std::to_string(rec.effect_id)
                          + " 下标非法（min=" + std::to_string(rec.min_arg_index)
                          + ", max=" + std::to_string(rec.max_arg_index) + "）";
            return false;
        }
        if (rec.evidence.empty()) {
            last_error_ = "custom_skill_combo_rules effect " + std::to_string(rec.effect_id)
                          + " evidence 为空（来源不可审计）";
            return false;
        }
        rules.emplace(rec.effect_id, std::move(rec));  // PK 表不会重复；emplace 兜底
    }
    if (rc != SQLITE_DONE) {
        last_error_ = std::string("custom_skill_combo_rules 扫描中断: ") + sqlite3_errmsg(db_);
        return false;
    }
    combo_rules_cache_ = std::move(rules);
    combo_rules_ok_ = true;
    return true;
}

const ComboRuleRecord* OfficialDataRepository::find_combo_rule(int effect_id) const {
    if (!combo_rules_ok_) {
        return nullptr;  // 未成功装载（调用方须先 load_combo_rules）
    }
    const auto it = combo_rules_cache_.find(effect_id);
    return it != combo_rules_cache_.end() ? &it->second : nullptr;
}

// ── 选择期路由（J327，2026-11-06）──────────────────────────────────────
// 授权来源：数据刀清缴线（用户批方向）+ R4 计划 §3
//（docs_local/docs/05-任务清单/数据刀清缴线二批计划.md；内核+DB 授权单 J327，
// 唯一内核+DB 写者 a01-j327）。自 skills.cpp loadSkills 两段选择期 id 开关表
//（27 plain + 微弱族 3）数据化迁移；种子见 tools/db_patches/j4/selection_routes_29.sql。
bool OfficialDataRepository::load_selection_routes() const {
    const std::lock_guard load_lock(g_query_mutex);   // 同 load_combo_rules
    if (selection_routes_loaded_) {
        return selection_routes_ok_;
    }
    selection_routes_loaded_ = true;
    selection_routes_ok_ = false;
    selection_routes_cache_.clear();

    Statement stmt(
        db_,
        "SELECT effect_id, phase, state, arg_adapter, schema_version, evidence "
        "FROM custom_skill_selection_routes"
    );
    if (!stmt) {
        // prepare 失败最常见 = 表缺失＝旧库未打 j4 迁移补丁。**显式失败**，
        // 不静默当"无路由"（R4 §3.2：旧库未打补丁应报缺迁移，不留静默旁路）。
        last_error_ = std::string("custom_skill_selection_routes 不可查询（缺 j4 迁移补丁?）: ")
                      + sqlite3_errmsg(db_);
        return false;
    }
    std::unordered_map<int, SelectionRouteRecord> routes;
    int rc = SQLITE_OK;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        SelectionRouteRecord rec;
        rec.effect_id = sqlite3_column_int(stmt.get(), 0);
        rec.phase = column_text(stmt.get(), 1);
        rec.state = column_text(stmt.get(), 2);
        rec.arg_adapter = column_text(stmt.get(), 3);
        rec.schema_version = sqlite3_column_int(stmt.get(), 4);
        rec.evidence = column_text(stmt.get(), 5);
        if (rec.schema_version != kSelectionRoutesSchemaVersion) {
            last_error_ = "custom_skill_selection_routes effect "
                          + std::to_string(rec.effect_id) + " schema_version="
                          + std::to_string(rec.schema_version) + " 不受支持（当前只认 "
                          + std::to_string(kSelectionRoutesSchemaVersion) + "）";
            return false;
        }
        if (rec.phase != kSelectionRoutePhaseSelection) {
            last_error_ = "custom_skill_selection_routes effect "
                          + std::to_string(rec.effect_id) + " phase=\"" + rec.phase
                          + "\" 越出首版白名单（只认 selection）";
            return false;
        }
        if (rec.state != kSelectionRouteStateFirstMoveRight) {
            // on_selected 实际只建 FIRST_MOVE_RIGHT 一个桶（R4 §3.2）——写别的
            // state 是"表面可配置、实际无效"的假接口，直接拒绝不静默。
            last_error_ = "custom_skill_selection_routes effect "
                          + std::to_string(rec.effect_id) + " state=\"" + rec.state
                          + "\" 越出首版白名单（on_selected 只注册 FIRST_MOVE_RIGHT 桶）";
            return false;
        }
        if (rec.arg_adapter != kSelectionRouteAdapterPlain
            && rec.arg_adapter != kSelectionRouteAdapterStaticElements) {
            last_error_ = "custom_skill_selection_routes effect "
                          + std::to_string(rec.effect_id) + " arg_adapter=\"" + rec.arg_adapter
                          + "\" 未知（只认 plain / skill_static_elements）";
            return false;
        }
        if (rec.evidence.empty()) {
            last_error_ = "custom_skill_selection_routes effect " + std::to_string(rec.effect_id)
                          + " evidence 为空（来源不可审计）";
            return false;
        }
        routes.emplace(rec.effect_id, std::move(rec));  // PK 表不会重复；emplace 兜底
    }
    if (rc != SQLITE_DONE) {
        last_error_ = std::string("custom_skill_selection_routes 扫描中断: ") + sqlite3_errmsg(db_);
        return false;
    }
    if (routes.empty()) {
        // 空表 = 种子被清/迁移半途（J327 派发口径：缺表/空表/版本不符/坏行全拒绝）。
        // 与 combo_rules 不同：路由表只为本特性而建，0 行没有任何合法部署形态。
        last_error_ = "custom_skill_selection_routes 为空表（0 行）——疑似未打 "
                      "tools/db_patches/j4/selection_routes_29.sql 种子或迁移半途";
        return false;
    }
    selection_routes_cache_ = std::move(routes);
    selection_routes_ok_ = true;
    return true;
}

const SelectionRouteRecord* OfficialDataRepository::find_selection_route(int effect_id) const {
    if (!selection_routes_ok_) {
        return nullptr;  // 未成功装载（调用方须先 load_selection_routes）
    }
    const auto it = selection_routes_cache_.find(effect_id);
    return it != selection_routes_cache_.end() ? &it->second : nullptr;
}

std::optional<int> OfficialDataRepository::find_monster_id_by_exact_name(const std::string& monster_name) const {
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT id FROM monsters "
        "WHERE json_extract(raw_json, '$.def_name') = ?1 "
        "LIMIT 1"
    );
    if (!stmt || !bind_text(stmt.get(), 1, trim(monster_name))) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }

    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }
    return sqlite3_column_int(stmt.get(), 0);
}

std::vector<LearnableMoveRecord> OfficialDataRepository::load_monster_learnable_moves(int monster_id) const {
    std::vector<LearnableMoveRecord> moves;
    if (!db_) {
        last_error_ = "database is not open";
        return moves;
    }

    Statement stmt(
        db_,
        "SELECT move_id, learning_lv "
        "FROM monster_learnable_moves "
        "WHERE monster_id = ?1 "
        "ORDER BY learning_lv ASC, move_id ASC"
    );
    if (!stmt || !bind_int(stmt.get(), 1, monster_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return moves;
    }

    while (stmt.step() == SQLITE_ROW) {
        LearnableMoveRecord item;
        item.move_id = sqlite3_column_int(stmt.get(), 0);
        item.learning_level = sqlite3_column_int(stmt.get(), 1);
        moves.push_back(std::move(item));
    }

    return moves;
}

std::vector<int> OfficialDataRepository::load_monster_hidden_moves(int monster_id) const {
    std::vector<int> moves;
    if (!db_) {
        last_error_ = "database is not open";
        return moves;
    }

    Statement stmt(
        db_,
        "SELECT move_id FROM hide_moves "
        "WHERE pet_id = ?1 "
        "ORDER BY move_id ASC"
    );
    if (!stmt || !bind_int(stmt.get(), 1, monster_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return moves;
    }

    while (stmt.step() == SQLITE_ROW) {
        moves.push_back(sqlite3_column_int(stmt.get(), 0));
    }

    return moves;
}

OracleMoves OfficialDataRepository::load_monster_oracle_moves(int monster_id) const {
    OracleMoves oracle;
    if (!db_) {
        last_error_ = "database is not open";
        return oracle;
    }

    // 分类判据用 moves 表的威力列（sp_hide_moves 自身无威力）：≥155 = 第五，
    // 其余（属性位 0 / 先三 85 / 150 位）= 1~4 号槽候选。kind 列不参与分类。
    Statement stmt(
        db_,
        "SELECT s.moves, COALESCE(m.power, 0) "
        "FROM sp_hide_moves s LEFT JOIN moves m ON m.id = s.moves "
        "WHERE s.monster = ?1 "
        "ORDER BY s.moves ASC"
    );
    if (!stmt || !bind_int(stmt.get(), 1, monster_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return oracle;
    }

    while (stmt.step() == SQLITE_ROW) {
        const int move_id = sqlite3_column_int(stmt.get(), 0);
        const int power = sqlite3_column_int(stmt.get(), 1);
        if (move_id <= 0) {
            continue;
        }
        if (power >= 155) {
            oracle.fifth_moves.push_back(move_id);
        } else {
            oracle.normal_moves.push_back(move_id);
        }
    }
    return oracle;
}

bool OfficialDataRepository::pet_has_move_effect(int monster_id, int effect_id) const {
    return pet_has_move_effect(monster_id, effect_id, nullptr);
}

bool OfficialDataRepository::pet_has_move_effect(int monster_id, int effect_id, bool* complete) const {
    if (complete) *complete = false;
    if (!db_) {
        last_error_ = "database is not open";
        return false;
    }

    Statement stmt(
        db_,
        "SELECT DISTINCT m.side_effect FROM moves m WHERE m.id IN ("
        "  SELECT move_id FROM monster_learnable_moves WHERE monster_id = ?1"
        "  UNION SELECT move_id FROM hide_moves WHERE pet_id = ?1"
        "  UNION SELECT moves FROM sp_hide_moves WHERE monster = ?1"
        ")"
    );
    if (!stmt || !bind_int(stmt.get(), 1, monster_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return false;
    }

    int rc;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        const std::vector<int> effects =
            parse_json_int_array(column_text(stmt.get(), 0));
        if (std::find(effects.begin(), effects.end(), effect_id) != effects.end()) {
            if (complete) *complete = true;
            return true;
        }
    }
    if (complete) *complete = rc == SQLITE_DONE;
    return false;
}

std::optional<MonsterRecord> OfficialDataRepository::load_monster(int monster_id) const {
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT "
        "id, "
        "COALESCE(json_extract(raw_json, '$.def_name'), ''), "
        "COALESCE(json_extract(raw_json, '$.type'), 0), "
        "COALESCE(soul_mark_id, 0), "
        "COALESCE(json_extract(raw_json, '$.gender'), 2), "
        "COALESCE(json_extract(raw_json, '$.hp'), 0), "
        "COALESCE(json_extract(raw_json, '$.atk'), 0), "
        "COALESCE(json_extract(raw_json, '$.def'), 0), "
        "COALESCE(json_extract(raw_json, '$.sp_atk'), 0), "
        "COALESCE(json_extract(raw_json, '$.sp_def'), 0), "
        "COALESCE(json_extract(raw_json, '$.spd'), 0) "
        "FROM monsters WHERE id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, monster_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }

    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    MonsterRecord monster;
    monster.id = sqlite3_column_int(stmt.get(), 0);
    monster.name = column_text(stmt.get(), 1);
    const int raw_type = sqlite3_column_int(stmt.get(), 2);
    monster.soul_mark_id = sqlite3_column_int(stmt.get(), 3);
    monster.gender = sqlite3_column_int(stmt.get(), 4);
    monster.hp = sqlite3_column_int(stmt.get(), 5);
    monster.atk = sqlite3_column_int(stmt.get(), 6);
    monster.def = sqlite3_column_int(stmt.get(), 7);
    monster.sp_atk = sqlite3_column_int(stmt.get(), 8);
    monster.sp_def = sqlite3_column_int(stmt.get(), 9);
    monster.spd = sqlite3_column_int(stmt.get(), 10);
    // 新 Unity 结构：双属性精灵 type 用合并 id，分解为两个单属性 id。
    const std::pair<int, int> components = decompose_type(raw_type);
    monster.type = components.first;
    monster.secondary_type = components.second;
    monster.learnable_moves = load_monster_learnable_moves(monster.id);
    monster.hidden_moves = load_monster_hidden_moves(monster.id);
    monster.oracle_moves = load_monster_oracle_moves(monster.id);
    return monster;
}

std::optional<MonsterRecord> OfficialDataRepository::load_monster_by_exact_name(const std::string& monster_name) const {
    const std::optional<int> monster_id = find_monster_id_by_exact_name(monster_name);
    return monster_id ? load_monster(*monster_id) : std::nullopt;
}

std::optional<SoulMarkRecord> OfficialDataRepository::load_soul_mark(int soul_mark_id) const {
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }
    if (soul_mark_id <= 0) {
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT idx, stat, effect_id, COALESCE(args, ''), "
        "COALESCE(desc, ''), COALESCE(intro, ''), COALESCE(star_level, 0) "
        "FROM new_se WHERE idx = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, soul_mark_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    SoulMarkRecord record;
    record.id = sqlite3_column_int(stmt.get(), 0);
    record.stat = sqlite3_column_int(stmt.get(), 1);
    record.effect_id = sqlite3_column_int(stmt.get(), 2);
    record.args = parse_int_list(column_text(stmt.get(), 3));
    record.can_reset = 0;  // 新 Unity 数据无 CanReset 字段
    record.description = column_text(stmt.get(), 4);
    record.intro = column_text(stmt.get(), 5);
    record.star_level = sqlite3_column_int(stmt.get(), 6);
    return record;
}

std::optional<CommonTraitRecord> OfficialDataRepository::load_common_trait(int idx) const {
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }
    if (idx <= 0) {
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT idx, stat, effect_id, COALESCE(args, ''), "
        "COALESCE(desc, ''), COALESCE(intro, ''), COALESCE(star_level, 0) "
        "FROM new_se WHERE idx = ?1 AND stat = 1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, idx)) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    CommonTraitRecord record;
    record.id = sqlite3_column_int(stmt.get(), 0);
    record.stat = sqlite3_column_int(stmt.get(), 1);
    record.effect_id = sqlite3_column_int(stmt.get(), 2);
    record.args = parse_int_list(column_text(stmt.get(), 3));
    record.description = column_text(stmt.get(), 4);
    record.intro = column_text(stmt.get(), 5);
    record.star_level = sqlite3_column_int(stmt.get(), 6);
    return record;
}

std::optional<EquipRecord> OfficialDataRepository::load_equip(int item_id) const {
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }
    if (item_id <= 0) {
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT item_id, COALESCE(name, ''), COALESCE(quality, 0), "
        "COALESCE(suit_id, 0), COALESCE(desc, '') "
        "FROM equip WHERE item_id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, item_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    EquipRecord record;
    record.item_id = sqlite3_column_int(stmt.get(), 0);
    record.name = column_text(stmt.get(), 1);
    record.quality = sqlite3_column_int(stmt.get(), 2);
    record.suit_id = sqlite3_column_int(stmt.get(), 3);
    record.desc = column_text(stmt.get(), 4);
    return record;
}

std::optional<SuitRecord> OfficialDataRepository::load_suit(int suit_id) const {
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }
    if (suit_id <= 0) {
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT id, COALESCE(name, ''), COALESCE(cloths, '[]'), COALESCE(suitdes, '') "
        "FROM suit WHERE id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, suit_id)) {
        last_error_ = sqlite3_errmsg(db_);
        return std::nullopt;
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    SuitRecord record;
    record.id = sqlite3_column_int(stmt.get(), 0);
    record.name = column_text(stmt.get(), 1);
    record.cloths = parse_json_int_array(column_text(stmt.get(), 2));
    record.suitdes = column_text(stmt.get(), 3);
    return record;
}

std::vector<EquipStatRecord> OfficialDataRepository::load_equip_stats(int item_id) const {
    std::vector<EquipStatRecord> rows;
    if (!db_ || item_id <= 0) {
        return rows;
    }

    Statement stmt(
        db_,
        "SELECT item_id, stat_index, amount, COALESCE(add_way, 0), COALESCE(scope, 'per_piece'), "
        "COALESCE(target_monster, 0), COALESCE(pvp, 1), COALESCE(pve, 1) "
        "FROM custom_equip_stats WHERE item_id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, item_id)) {
        return rows;   // custom 表可能尚未建（旧库）——视为无数值，不报错
    }
    while (stmt.step() == SQLITE_ROW) {
        EquipStatRecord row;
        row.item_id = sqlite3_column_int(stmt.get(), 0);
        row.stat_index = sqlite3_column_int(stmt.get(), 1);
        row.amount = sqlite3_column_int(stmt.get(), 2);
        row.add_way = sqlite3_column_int(stmt.get(), 3);
        row.scope = column_text(stmt.get(), 4);
        row.target_monster = sqlite3_column_int(stmt.get(), 5);
        row.pvp = sqlite3_column_int(stmt.get(), 6);
        row.pve = sqlite3_column_int(stmt.get(), 7);
        rows.push_back(std::move(row));
    }
    return rows;
}

std::optional<NatureRecord> OfficialDataRepository::load_nature(int nature_id) const {
    if (!db_ || nature_id < 0) {
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT id, COALESCE(name, ''), COALESCE(atk, 1.0), COALESCE(sp_atk, 1.0), "
        "COALESCE(def, 1.0), COALESCE(sp_def, 1.0), COALESCE(spd, 1.0) "
        "FROM nature WHERE id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, nature_id)) {
        return std::nullopt;   // nature 表可能尚未建（旧库）——视为无性格
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    NatureRecord record;
    record.id = sqlite3_column_int(stmt.get(), 0);
    record.name = column_text(stmt.get(), 1);
    record.mult[0] = sqlite3_column_double(stmt.get(), 2);  // 攻
    record.mult[1] = sqlite3_column_double(stmt.get(), 3);  // 特攻
    record.mult[2] = sqlite3_column_double(stmt.get(), 4);  // 防
    record.mult[3] = sqlite3_column_double(stmt.get(), 5);  // 特防
    record.mult[4] = sqlite3_column_double(stmt.get(), 6);  // 速
    return record;
}

std::optional<TitleRecord> OfficialDataRepository::load_title(int title_id) const {
    if (!db_ || title_id <= 0) {
        return std::nullopt;
    }
    Statement stmt(
        db_,
        "SELECT id, COALESCE(name, ''), COALESCE(atk, 0), COALESCE(sp_atk, 0), "
        "COALESCE(def, 0), COALESCE(sp_def, 0), COALESCE(spd, 0), COALESCE(hp, 0), "
        "COALESCE(target_monster, 0), COALESCE(memo, '') "
        "FROM title_stats WHERE id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, title_id)) {
        return std::nullopt;   // title_stats 表可能尚未建（旧库）——视为无称号
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }
    TitleRecord record;
    record.id = sqlite3_column_int(stmt.get(), 0);
    record.name = column_text(stmt.get(), 1);
    record.stats[0] = sqlite3_column_int(stmt.get(), 2);   // 攻
    record.stats[1] = sqlite3_column_int(stmt.get(), 3);   // 特攻
    record.stats[2] = sqlite3_column_int(stmt.get(), 4);   // 防
    record.stats[3] = sqlite3_column_int(stmt.get(), 5);   // 特防
    record.stats[4] = sqlite3_column_int(stmt.get(), 6);   // 速
    record.stats[5] = sqlite3_column_int(stmt.get(), 7);   // 体
    record.target_monster = sqlite3_column_int(stmt.get(), 8);
    record.memo = column_text(stmt.get(), 9);
    return record;
}

std::optional<int> OfficialDataRepository::find_title_id_by_name(
    const std::string& name_prefix) const {
    if (!db_ || name_prefix.empty()) {
        return std::nullopt;
    }
    Statement stmt(
        db_,
        "SELECT id FROM title_stats WHERE name LIKE ?1 || '%' ORDER BY id LIMIT 1"
    );
    if (!stmt || !bind_text(stmt.get(), 1, name_prefix)) {
        return std::nullopt;   // title_stats 表可能尚未建（旧库）
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }
    return sqlite3_column_int(stmt.get(), 0);
}

std::optional<MintmarkRecord> OfficialDataRepository::load_mintmark(int item_id) const {
    if (!db_ || item_id <= 0) {
        return std::nullopt;
    }

    Statement stmt(
        db_,
        "SELECT id, COALESCE(name, ''), COALESCE(effect_des, ''), COALESCE(type, 0), "
        "COALESCE(grade, 0), COALESCE(quality, 0), COALESCE(class_id, 0), "
        "COALESCE(arg_json, '[]'), COALESCE(base_json, '[]'), COALESCE(max_json, '[]'), "
        "COALESCE(monster_ids, '[]'), COALESCE(hide, 0), COALESCE(extra_json, '[]') "
        "FROM mintmark WHERE id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, item_id)) {
        return std::nullopt;   // mintmark 表可能尚未建（旧库）
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    MintmarkRecord record;
    record.id = sqlite3_column_int(stmt.get(), 0);
    record.name = column_text(stmt.get(), 1);
    record.effect_des = column_text(stmt.get(), 2);
    record.type = sqlite3_column_int(stmt.get(), 3);
    record.grade = sqlite3_column_int(stmt.get(), 4);
    record.quality = sqlite3_column_int(stmt.get(), 5);
    record.class_id = sqlite3_column_int(stmt.get(), 6);
    const auto read6 = [&](int col, std::array<int, 6>& out) {
        const std::vector<int> v = parse_json_int_array(column_text(stmt.get(), col));
        for (std::size_t i = 0; i < out.size() && i < v.size(); ++i) {
            out[i] = v[i];
        }
    };
    // 官方 mintmark 六维序 = [攻, 防, 特攻, 特防, 速, 体]（圣·虚无 effect_des 实测钉死：
    // "攻击/防御/特防/速度/体力"五项 ↔ max=[55,25,0,25,35,90]——防在 index1、特攻恒 0
    // 在 index2；圣·元素 max=[55,30,0,30,30,85] 同构印证）。⚠️ 与引擎 NumericalPropertyIndex
    // 序 [攻,特攻,防,特防,速,体] 不同，此处重排，调用方拿到的统一是引擎序。
    // extra_json = 官方 2026 改版新增的"附加属性"（全库 342 件 type3 有值）：强化满的
    // 实际面板 = max + extra。口径对账钉死（2026-09-28 官方面板）：圣战之锋α
    // max=[55,25,0,25,30,80] + extra=[5,3,0,3,2,2] = [60,28,0,28,32,82]——与游戏内
    // 刻印加成（攻击 2×60+65=185 等）及 seerinfo 刻印库逐一吻合；漏算 extra 会让
    // 面板系统性偏低（圣战之锋系列攻 −10、防 −6、体 −4/件）。旧库无此列时 COALESCE 为空。
    std::array<int, 6> raw_arg{}, raw_base{}, raw_max{}, raw_extra{};
    read6(7, raw_arg);
    read6(8, raw_base);
    read6(9, raw_max);
    read6(12, raw_extra);
    for (int i = 0; i < 6; ++i) {
        raw_max[i] += raw_extra[i];
    }
    const auto to_engine_order = [](const std::array<int, 6>& raw) {
        return std::array<int, 6>{raw[0], raw[2], raw[1], raw[3], raw[4], raw[5]};
    };
    record.stat_arg = to_engine_order(raw_arg);
    record.stat_base = to_engine_order(raw_base);
    record.stat_max = to_engine_order(raw_max);
    record.monster_ids = parse_json_int_array(column_text(stmt.get(), 10));
    record.hide = sqlite3_column_int(stmt.get(), 11) != 0;
    return record;
}

std::optional<BattleItemRecord> OfficialDataRepository::load_battle_item(int item_id) const {
    if (!db_ || item_id <= 0) {
        return std::nullopt;
    }

    // hp / pp / remove_mon_stat 保留 NULL 语义（官方 JSON 无该字段 = 无此效果），
    // 不能 COALESCE 成 0——0 会和"回复 0 点"混淆，也让"带 HP 效果"判定失真。
    Statement stmt(
        db_,
        "SELECT item_id, COALESCE(name, ''), COALESCE(item_type, 0), hp, pp, remove_mon_stat, "
        "COALESCE(remove_all_mon_stat, 0), COALESCE(remove_bt_lv_down, 0), "
        "COALESCE(bonus, 0), COALESCE(max_count, 0) "
        "FROM battle_items WHERE item_id = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, item_id)) {
        return std::nullopt;   // battle_items 表可能尚未建（旧库）——视为无此物品
    }
    if (stmt.step() != SQLITE_ROW) {
        return std::nullopt;
    }

    const auto column_nullable_int = [stmt = stmt.get()](int column) -> std::optional<int> {
        if (sqlite3_column_type(stmt, column) == SQLITE_NULL) {
            return std::nullopt;
        }
        return sqlite3_column_int(stmt, column);
    };

    BattleItemRecord record;
    record.item_id = sqlite3_column_int(stmt.get(), 0);
    record.name = column_text(stmt.get(), 1);
    record.item_type = sqlite3_column_int(stmt.get(), 2);
    record.hp = column_nullable_int(3);
    record.pp = column_nullable_int(4);
    record.remove_mon_stat = column_nullable_int(5);
    record.remove_all_mon_stat = sqlite3_column_int(stmt.get(), 6);
    record.remove_bt_lv_down = sqlite3_column_int(stmt.get(), 7);
    record.bonus = sqlite3_column_double(stmt.get(), 8);
    record.max_count = sqlite3_column_int(stmt.get(), 9);
    return record;
}

// 去除官方富文本标记（[color=#xxx]...[/color]、[sprite name=xxx]、\n 转义）。
std::string strip_rich_text(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    std::size_t i = 0;
    const std::size_t n = raw.size();
    while (i < n) {
        if (raw[i] == '[') {
            const std::size_t close = raw.find(']', i);
            if (close != std::string::npos) {
                const std::string tag = raw.substr(i + 1, close - i - 1);
                const bool is_rich = tag.rfind("color", 0) == 0 || tag.rfind("/color", 0) == 0
                    || tag.rfind("size", 0) == 0 || tag.rfind("/size", 0) == 0
                    || tag.rfind("sprite", 0) == 0;
                if (is_rich) {
                    i = close + 1;
                    continue;
                }
            }
        }
        if (raw[i] == '\\' && i + 1 < n && raw[i + 1] == 'n') {
            out += '\n';
            i += 2;
            continue;
        }
        out += raw[i];
        ++i;
    }
    return out;
}

std::optional<SoulMarkDisplayRecord> OfficialDataRepository::load_soul_mark_display_by_monster(
    int monster_id
) const {
    const std::vector<SoulMarkDisplayRecord> all = load_soul_mark_displays_by_monster(monster_id);
    if (all.empty()) {
        return std::nullopt;
    }
    return all.back();   // 多版本取 icon_id 最大（= 当前版本，含神谕版）
}

std::vector<SoulMarkDisplayRecord> OfficialDataRepository::load_soul_mark_displays_by_monster(int monster_id) const {
    return load_soul_mark_displays_by_monster(monster_id, nullptr);
}

std::vector<SoulMarkDisplayRecord> OfficialDataRepository::load_soul_mark_displays_by_monster(
    int monster_id, bool* complete
) const {
    if (complete) *complete = false;
    std::vector<SoulMarkDisplayRecord> rows;
    if (!db_) {
        last_error_ = "database is not open";
        return rows;
    }

    Statement stmt(
        db_,
        "SELECT id, pet_id, effect_id, COALESCE(kind, '[]'), COALESCE(args, ''), "
        "COALESCE(tips, ''), COALESCE(come, '') FROM effect_icon"
    );
    if (!stmt) {
        last_error_ = sqlite3_errmsg(db_);
        return rows;
    }

    // pet_id 是 JSON 数组字符串（如 "[4911]"），必须解析后精确比对，
    // LIKE 匹配会把 14911 误认成 4911。多行（基础/强化/神谕版本）按 icon_id 升序返回。
    int rc;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        const std::vector<int> pet_ids = parse_json_int_array(column_text(stmt.get(), 1));
        if (std::find(pet_ids.begin(), pet_ids.end(), monster_id) == pet_ids.end()) {
            continue;
        }
        SoulMarkDisplayRecord record;
        record.monster_id = monster_id;
        record.icon_id = sqlite3_column_int(stmt.get(), 0);
        record.effect_id = sqlite3_column_int(stmt.get(), 2);
        record.kind_tags = parse_json_int_array(column_text(stmt.get(), 3));
        record.args = parse_int_list(column_text(stmt.get(), 4));
        record.tips = column_text(stmt.get(), 5);
        record.tips_plain = strip_rich_text(record.tips);
        record.come = column_text(stmt.get(), 6);
        auto it = rows.begin();
        while (it != rows.end() && it->icon_id < record.icon_id) {
            ++it;
        }
        rows.insert(it, std::move(record));
    }
    if (complete) *complete = rc == SQLITE_DONE;
    return rows;
}

std::optional<TermRecord> OfficialDataRepository::load_term(const std::string& term_name) const {
    if (!db_) {
        last_error_ = "database is not open";
        return std::nullopt;
    }

    auto run = [&](const char* sql) -> std::optional<TermRecord> {
        Statement stmt(db_, sql);
        if (!stmt || !bind_text(stmt.get(), 1, term_name)) {
            last_error_ = sqlite3_errmsg(db_);
            return std::nullopt;
        }
        if (stmt.step() != SQLITE_ROW) {
            return std::nullopt;
        }
        TermRecord record;
        record.id = sqlite3_column_int(stmt.get(), 0);
        record.kind = sqlite3_column_int(stmt.get(), 1);
        record.name = column_text(stmt.get(), 2);
        record.description = strip_rich_text(column_text(stmt.get(), 3));
        return record;
    };

    if (auto record = run(
            "SELECT id, kind, kinddes, COALESCE(desc, '') FROM effect_des WHERE kinddes = ?1")) {
        return record;
    }
    return run(
        "SELECT id, kind, kinddes, COALESCE(desc, '') FROM effect_des WHERE kinddes LIKE ?1 LIMIT 1");
}

std::vector<TermRecord> OfficialDataRepository::load_terms_by_kind(int kind) const {
    std::vector<TermRecord> records;
    if (!db_) {
        last_error_ = "database is not open";
        return records;
    }

    Statement stmt(
        db_,
        "SELECT id, kind, kinddes, COALESCE(desc, '') FROM effect_des WHERE kind = ?1"
    );
    if (!stmt || !bind_int(stmt.get(), 1, kind)) {
        last_error_ = sqlite3_errmsg(db_);
        return records;
    }
    while (stmt.step() == SQLITE_ROW) {
        TermRecord record;
        record.id = sqlite3_column_int(stmt.get(), 0);
        record.kind = sqlite3_column_int(stmt.get(), 1);
        record.name = column_text(stmt.get(), 2);
        record.description = strip_rich_text(column_text(stmt.get(), 3));
        records.push_back(std::move(record));
    }
    return records;
}

std::vector<EffectTemplateRecord> OfficialDataRepository::load_all_effect_templates() const {
    std::vector<EffectTemplateRecord> records;
    if (!db_) {
        last_error_ = "database is not open";
        return records;
    }

    Statement stmt(
        db_,
        "SELECT id, COALESCE(args_num, 0), COALESCE(info, ''), COALESCE(param, '') "
        "FROM effect_info"
    );
    if (!stmt) {
        last_error_ = sqlite3_errmsg(db_);
        return records;
    }
    while (stmt.step() == SQLITE_ROW) {
        EffectTemplateRecord record;
        record.id = sqlite3_column_int(stmt.get(), 0);
        record.args_num = sqlite3_column_int(stmt.get(), 1);
        record.info = column_text(stmt.get(), 2);
        record.param = column_text(stmt.get(), 3);
        records.push_back(std::move(record));
    }
    return records;
}

void OfficialDataRepository::ensure_type_components_cache() const {
    if (type_components_cache_loaded_ || !db_) {
        return;
    }
    // en 名 -> 单属性 id（如 "grass" -> 1）。仅单元素数组为单属性。
    std::unordered_map<std::string, int> name_to_id;
    std::vector<std::pair<int, std::pair<std::string, std::string>>> pending_combined;

    Statement stmt(db_, "SELECT id, en FROM skill_types");
    if (!stmt) {
        return;
    }
    int rc;
    while ((rc = stmt.step()) == SQLITE_ROW) {
        const int id = sqlite3_column_int(stmt.get(), 0);
        const std::string raw_en = column_text(stmt.get(), 1);
        const std::vector<std::string> names = parse_json_string_array(raw_en);
        if (names.size() == 1) {
            type_components_cache_[id] = {id, 0};
            name_to_id[names[0]] = id;
        } else if (names.size() == 2) {
            pending_combined.emplace_back(id, std::make_pair(names[0], names[1]));
        } else {
            // J322 未知属性审计：en 数组长度非法（0 个名字 / >2 个）——这条 type_id
            // 无法表达组件集合，克制的全组合聚合会静默算错。记账响亮报出。
            type_audit::instance().record(
                "skill_types.en", id, "",
                "skill_types id=" + std::to_string(id) + " 的 en 数组长度=" +
                    std::to_string(names.size()) + "（合法值 1=单属性 / 2=复合），raw=" +
                    raw_en,
                type_audit::source_of(__FILE__, __LINE__));
        }
    }

    if (rc != SQLITE_DONE) {
        type_components_cache_.clear();
        return;
    }

    for (const auto& [id, names] : pending_combined) {
        const auto ait = name_to_id.find(names.first);
        const auto bit = name_to_id.find(names.second);
        // J322 未知属性审计：复合条目引用的组件名字必须在单属性名集里有归属
        //（如 "light"→12）。旧实现静默填 0（组件被丢成"空"），聚合与本系判定
        // 会静默算错——现在记账响亮报出；组件仍填 0 保持容错（报告在启动统一判定）。
        if (ait == name_to_id.end()) {
            type_audit::instance().record(
                "skill_types.en", id, names.first,
                "skill_types id=" + std::to_string(id) + "（复合）引用的组件名 '" +
                    names.first + "' 不在任何单属性行里（en='" + names.second +
                    "' 为另一组件），无法分解",
                type_audit::source_of(__FILE__, __LINE__));
        }
        if (bit == name_to_id.end()) {
            type_audit::instance().record(
                "skill_types.en", id, names.second,
                "skill_types id=" + std::to_string(id) + "（复合）引用的组件名 '" +
                    names.second + "' 不在任何单属性行里（en='" + names.first +
                    "' 为另一组件），无法分解",
                type_audit::source_of(__FILE__, __LINE__));
        }
        type_components_cache_[id] = {ait != name_to_id.end() ? ait->second : 0,
                                      bit != name_to_id.end() ? bit->second : 0};
    }
    type_components_cache_loaded_ = true;
}

std::pair<int, int> OfficialDataRepository::decompose_type(int type_id) const {
    ensure_type_components_cache();
    const auto it = type_components_cache_.find(type_id);
    if (it == type_components_cache_.end()) {
        return {type_id, 0};
    }
    return it->second;
}

bool OfficialDataRepository::load_elemental_restraints(
    std::vector<std::vector<double>>& matrix
) const {
    if (!db_) {
        last_error_ = "database is not open";
        return false;
    }

    // en 名 -> 单属性 id（克制表用 en 名作外键，需映射回 skill_types.id）。
    std::unordered_map<std::string, int> name_to_id;
    {
        Statement stmt(
            db_,
            "SELECT id, en FROM skill_types WHERE json_array_length(en) = 1"
        );
        if (!stmt) {
            last_error_ = sqlite3_errmsg(db_);
            return false;
        }
        while (stmt.step() == SQLITE_ROW) {
            const int id = sqlite3_column_int(stmt.get(), 0);
            const std::vector<std::string> names =
                parse_json_string_array(column_text(stmt.get(), 1));
            if (names.size() == 1) {
                name_to_id[names[0]] = id;
            }
        }
        // J322：单属性名集与映射表共用同一条权威来源（skill_types 单属性行）。
        // 复合行不进本 name_to_id——types_relation 的外键是单属性 en 名，
        // 复合名若出现在 types_relation 属数据错误，下面逐行记账。
    }

    Statement stmt(
        db_,
        "SELECT attacker_type, defender_type, multiple FROM types_relation"
    );
    if (!stmt) {
        last_error_ = sqlite3_errmsg(db_);
        return false;
    }
    while (stmt.step() == SQLITE_ROW) {
        const std::string attacker = column_text(stmt.get(), 0);
        const std::string defender = column_text(stmt.get(), 1);
        const double multiple = sqlite3_column_double(stmt.get(), 2);

        const auto ait = name_to_id.find(attacker);
        const auto dit = name_to_id.find(defender);
        if (ait == name_to_id.end() || dit == name_to_id.end()) {
            // J322 未知属性审计：克制表引用的名字不在单属性名集——旧实现静默
            // continue（该格落缺省 1.0，克制动静默错）。现在记账，启动统一响亮报出。
            const std::string src = type_audit::source_of(__FILE__, __LINE__);
            if (ait == name_to_id.end()) {
                type_audit::instance().record(
                    "types_relation", -1, attacker,
                    "types_relation 行 attacker_type='" + attacker + "'（defender='" +
                        defender + "'，multiple=" + std::to_string(multiple) +
                        "）不在单属性名集，该格克制值被丢弃",
                    src);
            }
            if (dit == name_to_id.end()) {
                type_audit::instance().record(
                    "types_relation", -1, defender,
                    "types_relation 行 defender_type='" + defender + "'（attacker='" +
                        attacker + "'，multiple=" + std::to_string(multiple) +
                        "）不在单属性名集，该格克制值被丢弃",
                    src);
            }
            continue;
        }
        const int attacker_id = ait->second;
        const int defender_id = dit->second;
        if (attacker_id < 0 || defender_id < 0 ||
            attacker_id >= static_cast<int>(matrix.size()) ||
            defender_id >= static_cast<int>(matrix[static_cast<std::size_t>(attacker_id)].size())) {
            continue;
        }
        // 直接存官方原始倍率 {0.0 免疫, 0.5 减半, 1.0 普通, 2.0 克制}。
        // 旧实现压缩成 int 三档把 0.5 减半丢成 0（免疫）→ 半克制伤害归 0 的 bug，已修复。
        matrix[static_cast<std::size_t>(attacker_id)][static_cast<std::size_t>(defender_id)] = multiple;
    }
    return true;
}

const std::unordered_map<int, std::pair<int, int>>& OfficialDataRepository::type_components() const {
    ensure_type_components_cache();
    return type_components_cache_;
}

std::string OfficialDataRepository::audit_type_references() const {
    if (!db_) {
        last_error_ = "database is not open";
        return {};
    }
    const std::string src = type_audit::source_of(__FILE__, __LINE__);
    auto& ledger = type_audit::instance();

    // ① moves.type_id 全量校验（排除 0 = 无属性哨兵，make_pet/空位合法值）。
    {
        Statement stmt(
            db_,
            "SELECT m.type_id, COUNT(*), MIN(m.id) FROM moves m "
            "WHERE m.type_id != 0 AND m.type_id NOT IN (SELECT id FROM skill_types) "
            "GROUP BY m.type_id ORDER BY m.type_id"
        );
        if (!stmt) {
            last_error_ = sqlite3_errmsg(db_);
            return {};
        }
        while (stmt.step() == SQLITE_ROW) {
            const int type_id = sqlite3_column_int(stmt.get(), 0);
            const int cnt = sqlite3_column_int(stmt.get(), 1);
            const int sample = sqlite3_column_int(stmt.get(), 2);
            ledger.record(
                "moves.type_id", type_id, "",
                "moves 表 " + std::to_string(cnt) + " 个技能（样例 id=" +
                    std::to_string(sample) + "）的 type_id=" + std::to_string(type_id) +
                    " 在 skill_types 里没有任何行——克制聚合与本系判定无映射可用",
                src);
        }
    }

    // ② monsters 属性全量校验（raw_json $.type；0 = 无属性合法值）。
    {
        Statement stmt(
            db_,
            "SELECT json_extract(raw_json, '$.type') AS t, COUNT(*), MIN(id) FROM monsters "
            "WHERE json_extract(raw_json, '$.type') != 0 "
            "AND json_extract(raw_json, '$.type') NOT IN (SELECT id FROM skill_types) "
            "GROUP BY t ORDER BY t"
        );
        if (!stmt) {
            // 旧库 raw_json 结构缺失等：审计不可用不阻断启动（报告为空）。
            return {};
        }
        while (stmt.step() == SQLITE_ROW) {
            const int type_id = sqlite3_column_int(stmt.get(), 0);
            const int cnt = sqlite3_column_int(stmt.get(), 1);
            const int sample = sqlite3_column_int(stmt.get(), 2);
            ledger.record(
                "monsters.type", type_id, "",
                "monsters 表 " + std::to_string(cnt) + " 只精灵（样例 id=" +
                    std::to_string(sample) + "）的 type=" + std::to_string(type_id) +
                    " 在 skill_types 里没有任何行——精灵属性无法映射到单属性集",
                src);
        }
    }

    return ledger.report();
}

OfficialDataStore& OfficialDataStore::instance() {
    static OfficialDataStore store;
    return store;
}

bool OfficialDataStore::initialize(const std::string& db_path) {
    return repository_.open_read_only(db_path);
}

void OfficialDataStore::shutdown() {
    repository_.close();
}

} // namespace official_data
