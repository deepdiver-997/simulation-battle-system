// Whole-battle baseline: scripted inputs, real factory/FSM/effects, no sockets or training.
// Build sim_bench_battle in Release. Usage: sim_bench_battle [--reuse-roster] [iterations] [case] [db-path]
#include <effects/effect.h>
#include <entities/definition_cache.h>
#include <entities/pet_factory.h>
#include <entities/soul_mark_manager.h>
#include <entities/suit_manager.h>
#include <fsm/battleContext.h>
#include <fsm/battleFsm.h>
#include <fsm/iControlBlock.h>
#include <server/battle_init.h>
#include <plugin/core_api.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Action = BattleFsm::ActionType;
constexpr int kMaxRounds = 60;
constexpr std::array<unsigned, 4> kSeeds{179u, 23u, 349u, 807u};

struct Fixture {
    const char* name;
    const char* lineup;
    bool scripted_swap = false;
};

// The JSON is a manually chosen lineup, not a stored official configuration export.
constexpr Fixture kCases[] = {
    {"duel", R"({"side1":[{"petId":12,"base":[120,100,115,110,105,480],"skills":[10038,10057,10001,10008,10009]}],
                 "side2":[{"petId":12,"base":[115,100,120,110,100,465],"skills":[10033,20017,10001,10008,10009]}]})"},
    {"reserves", R"({"side1":[{"petId":6,"base":[120,115,130,130,100,500],"skills":[20010,10004,10018,10024,10027]},
                               {"petId":120,"base":[105,105,110,110,115,470],"skills":[10001,10088,10297,10354,10355]}],
                      "side2":[{"petId":12,"base":[110,105,130,130,110,480],"skills":[20017,10038,10008,10009,10033]},
                               {"petId":6,"base":[100,110,110,110,90,450],"skills":[20010,10004,10018,10024,10027]}],
                      "medicines":{"side1":{"300011":1}}})", true},
    {"effect-dense", R"({"pvp":true,
        "side1":[{"petId":4762,"trustBar":true,"base":[160,140,150,150,150,900],"skills":[29047,37912,29048,37913,37914]},
                 {"petId":4912,"trustBar":true,"base":[150,140,130,130,140,700],"skills":[38283,10033,10038,10009,10008]},
                 {"petId":6,"skills":[20010,10004,10018,10024,10027]},
                 {"petId":12,"skills":[10038,10057,10001,10008,10009]},
                 {"petId":120,"skills":[10001,10088,10297,10354,10355]},
                 {"petId":3683,"trustBar":true,"skills":[32396,10009,10004,10033,10001]}],
        "side2":[{"petId":3683,"trustBar":true,"base":[156,140,150,150,125,780],"skills":[32396,10009,10004,10033,10001]},
                 {"petId":120,"skills":[10001,10088,10297,10354,10355]},
                 {"petId":4912,"trustBar":true,"base":[146,140,130,130,130,700],"skills":[38283,10033,10038,10009,10008]},
                 {"petId":6,"skills":[20010,10004,10018,10024,10027]},
                 {"petId":12,"skills":[10038,10057,10001,10008,10009]},
                 {"petId":4762,"trustBar":true,"skills":[29047,37912,29048,37913,37914]}]})"},
};

struct Coverage {
    std::set<int> states;
    std::set<int> moves;
    std::map<EventType, unsigned> events;
    unsigned samples = 0;
    unsigned replacements = 0;
    unsigned medicines = 0;
};

struct Control final : IControlBlock {
    explicit Control(Coverage* coverage) : coverage(coverage) {}
    void wait_for_input(BattleContext*) override {}
    void async_write(int, const std::string& data, BattleContext*, BattleFsm*) override {
        throw std::runtime_error("scripted input rejected: " + data);
    }
    void on_fsm_paused(BattleContext* ctx) override {
        if (!coverage) return;
        if (ctx->tape_.overflowed()) throw std::runtime_error("coverage tape overflow");
        for (const auto& s : ctx->tape_.samples()) {
            ++coverage->samples;
            coverage->states.insert(s.state);
            for (const auto& event : s.events) {
                ++coverage->events[event.type];
                if (event.type == EventType::EVENT_SKILL_USED) coverage->moves.insert(event.skill_id);
            }
        }
        ctx->tape_.clear_delivered();
    }
    Coverage* coverage;
};

// Use the same decision driver in timed and coverage passes. Prefer slot 0 on
// the first action of a match, then rotate attacks so PP exhaustion is genuine.
void submit(BattleContext& ctx, const Fixture& fixture, Coverage* coverage) {
    const int side = ctx.current_player_id_;
    const auto& robot = ctx.seerRobot[side];
    const int active = ctx.on_stage[side];
    auto send = [&](Action action, int index) {
        const int packet[4]{side, static_cast<int>(action), index, 0};
        ctx.push_input(packet);
    };
    if (ctx.currentState == State::CHOOSE_AFTER_DEATH) {
        for (int i = 0; i < 6; ++i) {
            if (i != active && robot.elfPets[i].hp() > 0) {
                if (coverage) ++coverage->replacements;
                return send(Action::CHOOSE_PET, i);
            }
        }
        throw std::runtime_error("death replacement has no live reserve");
    }
    if (ctx.forced_expel_pending[side]) return send(Action::NONE, 0);
    if (fixture.scripted_swap && ctx.roundCount == 1 && active == 0 &&
        robot.elfPets[1].hp() > 0 && !robot.elfPets[1].is_locked) {
        return send(Action::CHOOSE_PET, 1);
    }
    if (fixture.scripted_swap && ctx.roundCount == 2 && side == 0 && !robot.medicines.empty()) {
        if (coverage) ++coverage->medicines;
        return send(Action::USE_MEDICINE, 0);
    }
    const auto& pet = robot.elfPets[active];
    for (int pass = 0; pass < 2; ++pass) {
        for (int n = 0; n < 5; ++n) {
            const int i = (n + ctx.roundCount) % 5;
            const auto& skill = pet.skills[i];
            if (ctx.roundCount != 0 && pass == 0 && skill.power <= 0) continue;
            if (skill.skill_usable(&ctx, side) &&
                skill.query_selectable(&ctx, side) == SkillSelectionResult::SELECTABLE) {
                return send(Action::SELECT_SKILL, i);
            }
        }
    }
    send(Action::NONE, 0);
}

struct Result {
    // config parse, factory/context, FSM, destruction, total (excludes checksum).
    std::array<double, 5> us;
    std::uint64_t digest;
    int rounds;
    bool knockout;
};

BattleCreateRequest read_lineup(const Fixture& fixture) {
    BattleCreateRequest lineup;
    std::string error;
    if (!server::decode_lineup_json(fixture.lineup, lineup, error)) throw std::runtime_error(error);
    return lineup;
}

using Roster = std::array<SeerRobot, 2>;
Roster assemble(const BattleCreateRequest& lineup) {
    return {SeerRobotFactory::create_robot(lineup.side1, lineup.medicines[0], lineup.equip_item_ids[0]),
            SeerRobotFactory::create_robot(lineup.side2, lineup.medicines[1], lineup.equip_item_ids[1])};
}

struct PreparedLineup {
    BattleCreateRequest config;
    Roster roster;
};

Result battle(const Fixture& fixture, unsigned seed, Coverage* coverage = nullptr,
              const PreparedLineup* prepared = nullptr) {
    using Micros = std::chrono::duration<double, std::micro>;
    const auto start = Clock::now();
    std::optional<BattleCreateRequest> per_battle_lineup;
    if (!prepared) per_battle_lineup.emplace(read_lineup(fixture));
    const auto& lineup = prepared ? prepared->config : *per_battle_lineup;
    const auto parsed = Clock::now();
    Control control(coverage);
    BattleFsm fsm(false, BattleFsm::LogMode::Quiet);
    std::uint64_t digest = 1;
    const auto mix = [&](std::uint64_t value) { digest = (digest ^ value) * 1099511628211ULL; };
    int rounds = 0;
    bool knockout = false;
    Clock::time_point ready, finished, cleanup;
    {
        std::optional<Roster> per_battle_roster;
        if (!prepared) per_battle_roster.emplace(assemble(lineup));
        const auto& roster = prepared ? prepared->roster : *per_battle_roster;
        BattleContext ctx(&control, roster.data(), lineup.pvp_battle, seed);
        ctx.max_rounds = kMaxRounds;
        ctx.effect_arg_fail_fast = true;
        ctx.enable_tape(coverage != nullptr);
        ready = Clock::now();
        fsm.run(&ctx);
        int submitted = 0;
        while (ctx.currentState != State::FINISHED) {
            if (!ctx.need_input() || ++submitted > 4 * (kMaxRounds + 1)) {
                throw std::runtime_error("FSM failed to reach a decision or terminal state");
            }
            submit(ctx, fixture, coverage);
            fsm.run(&ctx);
        }
        finished = Clock::now();
        if (!ctx.finish_flag || ctx.effect_arg_faulted) throw std::runtime_error("battle aborted");
        rounds = ctx.roundCount;
        mix(rounds);
        mix(ctx.rng().state());
        for (int side = 0; side < 2; ++side) {
            const auto alive = ctx.settlement_alive_count(side);
            knockout |= alive == 0;
            mix(alive);
            mix(ctx.on_stage[side]);
            mix(ctx.skill_use_seq[side]);
            for (const auto& pet : ctx.seerRobot[side].elfPets) {
                mix(pet.hp());
                for (const auto& skill : pet.skills) mix(skill.pp);
            }
        }
        if (!knockout && rounds != kMaxRounds) throw std::runtime_error("unexpected terminal state");
        cleanup = Clock::now();
    }
    const auto end = Clock::now();
    return {{Micros(parsed - start).count(), Micros(ready - parsed).count(),
             Micros(finished - ready).count(), Micros(end - cleanup).count(),
             Micros((end - start) - (cleanup - finished)).count()}, digest, rounds, knockout};
}

void run(const Fixture& fixture, int iterations, bool reuse_roster) {
    std::optional<PreparedLineup> template_roster;
    if (reuse_roster) {
        auto lineup = read_lineup(fixture);
        template_roster.emplace(PreparedLineup{lineup, assemble(lineup)});
    }
    const auto* prepared = template_roster ? &*template_roster : nullptr;
    Coverage trace;
    std::array<std::uint64_t, kSeeds.size()> expected{};
    for (std::size_t i = 0; i < kSeeds.size(); ++i) {
        expected[i] = battle(fixture, kSeeds[i], &trace).digest;
        if (battle(fixture, kSeeds[i], nullptr, prepared).digest != expected[i])
            throw std::runtime_error("prepared roster or coverage changed outcome");
    }
    std::array<std::vector<double>, 5> timings;
    long long rounds = 0;
    int knockouts = 0;
    const auto start = Clock::now();
    for (int i = 0; i < iterations; ++i) {
        const auto index = static_cast<std::size_t>(i) % kSeeds.size();
        const auto result = battle(fixture, kSeeds[index], nullptr, prepared);
        if (result.digest != expected[index]) throw std::runtime_error("deterministic replay drifted");
        rounds += result.rounds;
        knockouts += result.knockout;
        for (std::size_t j = 0; j < timings.size(); ++j) timings[j].push_back(result.us[j]);
    }
    const auto wall = std::chrono::duration<double>(Clock::now() - start).count();
    if (knockouts == 0) throw std::runtime_error("fixture did not reach a knockout");
    constexpr const char* kPhases[]{"config", "assemble/init", "fsm/decisions", "cleanup", "total"};
    std::cout << '\n' << fixture.name << " mode=" << (reuse_roster ? "reuse-roster" : "full") << " n=" << iterations << " knockouts=" << knockouts
              << " capped=" << iterations - knockouts << " avg_completed_rounds=" << double(rounds) / iterations
              << " battles/s=" << iterations / wall << '\n';
    for (std::size_t j = 0; j < timings.size(); ++j) {
        auto& sample = timings[j];
        std::sort(sample.begin(), sample.end());
        const auto p95 = sample.size() - 1 - sample.size() / 20;
        std::cout << "  " << kPhases[j] << " us: p50=" << sample[sample.size() / 2]
                  << " p95=" << sample[p95] << '\n';
    }
    std::cout << "  untimed coverage (" << kSeeds.size() << " seeds): states=" << trace.states.size()
              << " samples=" << trace.samples << " observed_moves=" << trace.moves.size()
              << " event_types=" << trace.events.size() << " swaps=" << trace.events[EventType::EVENT_SWAP]
              << " death_replacements=" << trace.replacements << " medicines=" << trace.medicines << '\n';
    std::cout << "  terminal digests:";
    for (const auto d : expected) std::cout << ' ' << std::hex << d;
    std::cout << std::dec << '\n';
}
struct ExternalFixture {
    std::string name;
    std::string lineup;
    bool scripted_swap;
};

std::vector<ExternalFixture> load_fixtures(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot read lineup file: " + path);
    const auto input = nlohmann::json::parse(in);
    if (!input.is_array() || input.empty()) throw std::runtime_error("lineup file must contain an array");
    std::vector<ExternalFixture> fixtures;
    std::set<std::string> names;
    for (const auto& entry : input) {
        const auto name = entry.at("name").get<std::string>();
        if (name.empty() || name == "all" || !names.insert(name).second)
            throw std::runtime_error("empty, reserved, or duplicate lineup name: " + name);
        fixtures.push_back({name, entry.at("lineup").dump(), entry.value("scriptedSwap", false)});
    }
    return fixtures;
}

nlohmann::json cache_stats() {
    auto stats = definition_cache::statistics();
    std::sort(stats.begin(), stats.end(), [](const auto& a, const auto& b) {
        return std::pair{a.kind, a.id} < std::pair{b.kind, b.id};
    });
    nlohmann::json result = nlohmann::json::array();
    constexpr const char* kKindNames[]{"skill", "monster", "soul_mark", "soul_display"};
    for (const auto& row : stats) {
        result.push_back({{"kind", kKindNames[static_cast<std::size_t>(row.kind)]}, {"id", row.id},
                          {"hits", row.hits}, {"misses", row.misses}, {"evictions", row.evictions},
                          {"load_ns", row.load_ns}});
    }
    return result;
}

double microseconds(Clock::duration time) {
    return std::chrono::duration<double, std::micro>(time).count();
}

nlohmann::json percentiles(std::vector<double>& samples) {
    std::sort(samples.begin(), samples.end());
    return {{"p50_us", samples[samples.size() / 2]},
            {"p95_us", samples[samples.size() - 1 - samples.size() / 20]}};
}

nlohmann::json bench_workers(const std::vector<BattleCreateRequest>& lineups, int iterations, int workers) {
    const auto start = Clock::now();
    std::vector<std::future<std::vector<double>>> pending;
    for (int worker = 0; worker < workers; ++worker) {
        pending.push_back(std::async(std::launch::async, [&, worker] {
            std::vector<double> samples;
            for (int i = worker; i < iterations; i += workers) {
                const auto begin = Clock::now();
                const auto roster = assemble(lineups[static_cast<std::size_t>(i) % lineups.size()]);
                if (roster[0].elfPets[0].id < 0) throw std::runtime_error("invalid assembled roster");
                samples.push_back(microseconds(Clock::now() - begin));
            }
            return samples;
        }));
    }
    std::vector<double> samples;
    for (auto& task : pending) {
        auto data = task.get();
        samples.insert(samples.end(), data.begin(), data.end());
    }
    auto result = percentiles(samples);
    result["workers"] = workers;
    result["rosters_per_second"] = iterations * 1e6 / microseconds(Clock::now() - start);
    return result;
}

nlohmann::json run_cache_suite(const std::vector<Fixture>& fixtures, int iterations, int workers,
                               std::string_view selected_mode, bool track_ids) {
    using Digests = std::array<std::uint64_t, kSeeds.size()>;
    std::vector<BattleCreateRequest> lineups;
    std::vector<Digests> expected;
    nlohmann::json report = {{"schema", 1}, {"fixtures", nlohmann::json::array()},
                            {"runs", nlohmann::json::array()}};
    // Compute the correctness oracle with retention OFF; the cold measurement
    // still starts with an empty definition cache (not a cold OS page cache).
    definition_cache::configure(0);
    for (const auto& fixture : fixtures) {
        lineups.push_back(read_lineup(fixture));
        auto& row = expected.emplace_back();
        for (std::size_t i = 0; i < kSeeds.size(); ++i) row[i] = battle(fixture, kSeeds[i]).digest;
        report["fixtures"].push_back({{"name", fixture.name}, {"digests", row}});
    }
    for (const std::string_view mode : {"off", "cold", "warm"}) {
        if (selected_mode != "all" && selected_mode != mode) continue;
        const auto capacity = mode == "off" ? 0 : definition_cache::kDefaultCapacity;
        definition_cache::configure(capacity, track_ids);
        double prewarm_us = 0.0;
        if (mode == "warm") {
            const auto start = Clock::now();
            for (const auto& lineup : lineups) (void)assemble(lineup);
            prewarm_us = microseconds(Clock::now() - start);
        }
        const auto before = cache_stats();
        std::vector<double> build, total;
        build.reserve(iterations);
        total.reserve(iterations);
        const auto start = Clock::now();
        for (int i = 0; i < iterations; ++i) {
            const auto fixture_index = static_cast<std::size_t>(i) % fixtures.size();
            const auto seed_index = (static_cast<std::size_t>(i) / fixtures.size()) % kSeeds.size();
            const auto run = battle(fixtures[fixture_index], kSeeds[seed_index]);
            if (run.digest != expected[fixture_index][seed_index])
                throw std::runtime_error("definition cache changed battle outcome");
            build.push_back(run.us[1]);
            total.push_back(run.us[4]);
        }
        const double per_second = iterations * 1e6 / microseconds(Clock::now() - start);
        const double first_build = build.front();
        auto init = percentiles(build);
        auto end_to_end = percentiles(total);
        auto after = cache_stats();
        auto& result = report["runs"].emplace_back(nlohmann::json{
            {"mode", mode}, {"iterations", iterations}, {"prewarm_us", prewarm_us},
            {"first_assemble_init_us", first_build}, {"assemble_init", init}, {"total", end_to_end},
            {"battles_per_second", per_second}, {"before_measurement", before}, {"stats", after}});
        std::cout << "cache=" << mode << " first build=" << first_build
                  << " us, build p50/p95=" << init["p50_us"] << '/' << init["p95_us"]
                  << " us, total p50/p95=" << end_to_end["p50_us"] << '/' << end_to_end["p95_us"]
                  << " us, battles/s=" << per_second << " prewarm=" << prewarm_us << " us\n";
        for (const auto& row : after) {
            if (row["id"] == -1) {
                std::cout << "  " << row["kind"].get<std::string>() << " cumulative hits=" << row["hits"]
                          << " misses=" << row["misses"] << " evictions=" << row["evictions"] << '\n';
            }
        }
        if (workers > 1) {
            definition_cache::configure(capacity);
            if (mode == "warm") for (const auto& lineup : lineups) (void)assemble(lineup);
            const auto concurrent = bench_workers(lineups, iterations, workers);
            result["concurrent_factory"] = concurrent;
            std::cout << "  concurrent factory: " << concurrent.dump() << '\n';
        }
    }
    return report;
}

nlohmann::json file_version(const std::filesystem::path& file) {
    return {{"file", file.filename().string()}, {"bytes", std::filesystem::file_size(file)},
            {"mtime_ticks", std::filesystem::last_write_time(file).time_since_epoch().count()}};
}

}  // namespace

int main(int argc, char** argv) {
    try {
        bool reuse_roster = false;
        int workers = 1;
        std::string pool_file, report_file, cache_mode;
        int arg = 1;
        while (arg < argc && std::string_view(argv[arg]).starts_with("--")) {
            const std::string_view option = argv[arg++];
            if (option == "--reuse-roster") {
                reuse_roster = true;
                continue;
            }
            if (arg >= argc) throw std::runtime_error("missing value for " + std::string(option));
            const std::string value = argv[arg++];
            if (option == "--lineups") pool_file = value;
            else if (option == "--stats") report_file = value;
            else if (option == "--cache") cache_mode = value;
            else if (option == "--workers") workers = std::stoi(value);
            else throw std::runtime_error("unrecognized option: " + std::string(option));
        }
        if (cache_mode.empty() && (!report_file.empty() || workers != 1)) cache_mode = "all";
        if (!cache_mode.empty() && cache_mode != "all" && cache_mode != "off" &&
            cache_mode != "cold" && cache_mode != "warm") throw std::runtime_error("invalid cache mode");
        if (reuse_roster && !cache_mode.empty()) throw std::runtime_error("roster reuse bypasses the factory cache");
        const int iterations = argc > arg ? std::stoi(argv[arg]) : 500;
        const std::string selected = argc > arg + 1 ? argv[arg + 1] : "all";
        const std::string db = argc > arg + 2 ? argv[arg + 2] : official_data::kDefaultOfficialDatabasePath;
        if (iterations <= 0 || workers <= 0 || workers > 64)
            throw std::runtime_error("iterations must be positive and workers must be 1..64");
        if (!report_file.empty() && std::filesystem::exists(report_file))
            throw std::runtime_error("refusing to overwrite report: " + report_file);
        const auto plugins = std::filesystem::canonical(argv[0]).parent_path() / "plugins";
        const auto warm_start = Clock::now();
        auto& moves = EffectFactory::getInstance((plugins / "moves_lib").string());
        auto& souls = SoulMarkManager::getInstance((plugins / "soul_lib").string());
        auto& suits = SuitManager::getInstance((plugins / "suit_lib").string());
        if (moves.registered_effect_ids().empty() || souls.registered_soulmark_ids().empty() ||
            suits.registered_suit_ids().empty()) throw std::runtime_error("missing same-build plugins");
        if (!PetFactory::initialize_runtime_data(db))
            throw std::runtime_error("could not initialize runtime data");
        std::cout << std::fixed << std::setprecision(2)
                  << "one-time plugin/DB setup ms="
                  << std::chrono::duration<double, std::milli>(Clock::now() - warm_start).count() << '\n';
        std::vector<Fixture> fixtures;
        const auto external = pool_file.empty() ? std::vector<ExternalFixture>{} : load_fixtures(pool_file);
        const auto select = [&](const Fixture& fixture) {
            if (selected == "all" || selected == fixture.name) fixtures.push_back(fixture);
        };
        if (external.empty()) {
            for (const auto& fixture : kCases) select(fixture);
        } else {
            for (const auto& entry : external) select({entry.name.c_str(), entry.lineup.c_str(), entry.scripted_swap});
        }
        if (fixtures.empty()) throw std::runtime_error("unknown case: " + selected);
        if (cache_mode.empty()) {
            for (const auto& fixture : fixtures) run(fixture, iterations, reuse_roster);
        } else {
            auto report = run_cache_suite(fixtures, iterations, workers, cache_mode, !report_file.empty());
            if (!report_file.empty()) {
                report["database"] = file_version(db);
                report["plugin_abi"] = kPluginAbiVersion;
                report["plugins"] = nlohmann::json::array();
                for (const auto& entry : std::filesystem::recursive_directory_iterator(plugins)) {
                    const auto ext = entry.path().extension();
                    if (!entry.is_regular_file() || (ext != ".so" && ext != ".dylib" && ext != ".dll")) continue;
                    auto version = file_version(entry.path());
                    version["group"] = entry.path().parent_path().filename().string();
                    report["plugins"].push_back(version);
                }
                if (!pool_file.empty()) report["lineup_file"] = file_version(pool_file);
                std::ofstream output(report_file);
                output << report.dump(2) << '\n';
                output.close();
                if (!output) throw std::runtime_error("failed to write report: " + report_file);
            }
        }
    } catch (const std::exception& ex) {
        std::cerr << "bench_battle: " << ex.what() << '\n';
        return 1;
    }
}
