// Factory cache regression: sharing never changes a live slot or the current ruleset.
#include <entities/definition_cache.h>
#include <entities/pet_factory.h>
#include <effects/effect.h>
#include <fsm/local_battle_control.h>

#include "scenario/scenario_harness.h"

#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <future>
#include <string>
#include <string_view>

namespace official_data {
struct DefinitionCacheTestAccess {
    static sqlite3* connection(OfficialDataRepository& repository) { return repository.db_; }
};
}

namespace {
BattlePetMessage lineup_pet() {
    BattlePetMessage message;
    message.pet_id = 12;
    message.chosen_skills_id = {10038, 10057, 10001, 10008, 10009};
    return message;
}

const auto* body(const ElfPet& pet) { return &pet.skills[0].effectBranches(); }

// The test-local authorizer rejects selected reads without editing the database.
struct ReadDenial {
    std::string_view table;
    std::string_view column;
    int denied = 0;
};

int deny_read(void* data, int action, const char* table, const char* column, const char*, const char*) {
    auto& fault = *static_cast<ReadDenial*>(data);
    if (action == SQLITE_READ && table && column && fault.table == table && fault.column == column) {
        ++fault.denied;
        return SQLITE_DENY;
    }
    return SQLITE_OK;
}

std::uint64_t skill_misses() {
    for (const auto& entry : definition_cache::statistics()) {
        if (entry.kind == definition_cache::Kind::Skill && entry.id == -1) return entry.misses;
    }
    return 0;
}
}

int main() {
    const auto db = official_data::kDefaultOfficialDatabasePath;
    CHECK(PetFactory::initialize_runtime_data(db), "load same-build effects and official data");
    auto message = lineup_pet();
    definition_cache::configure(64, true);
    auto first = PetFactory::create_pet(message);
    auto second = PetFactory::create_pet(message);
    CHECK(body(first) == body(second), "default skill definitions are shared across factory calls");
    CHECK_EQ(skill_misses(), 5u, "warm construction compiles no additional skill definitions");
    first.skills[0].pp = 0;
    first.skills[0].is_locked = true;
    CHECK(second.skills[0].pp > 0 && !second.skills[0].is_locked, "battle slots own their runtime fields");

    auto variant = message;
    const auto& records = second.skills[0].rawEffectRecords();
    const auto effect = std::find_if(records.begin(), records.end(), [](const auto& record) {
        return record.effect_id == 6;
    });
    CHECK(effect != records.end() && !effect->args.empty(), "fixture has an overridable effect");
    const int original = effect->args[0];
    variant.effect_params.push_back({10038, 6, 0, original + 1});
    const auto changed = PetFactory::create_pet(variant);
    CHECK(body(changed) != body(second), "parameter variants bypass the default definition");
    const auto& changed_records = changed.skills[0].rawEffectRecords();
    const auto changed_effect = std::find_if(changed_records.begin(), changed_records.end(), [](const auto& record) {
        return record.effect_id == 6;
    });
    CHECK(changed_effect != changed_records.end() && changed_effect->args[0] == original + 1 &&
              effect->args[0] == original, "the variant cannot write back into the default definition");
    variant.effect_params.clear();
    variant.disabled_effects.skill_effects = {6};
    const auto disabled = PetFactory::create_pet(variant);
    CHECK(body(disabled) != body(second) && std::none_of(disabled.skills[0].rawEffectRecords().begin(),
              disabled.skills[0].rawEffectRecords().end(), [](const auto& record) { return record.effect_id == 6; }),
          "disabled effects are not restored by a hit");

    auto invalid = message;
    invalid.chosen_skills_id[4] = invalid.chosen_skills_id[0];
    bool rejected = false;
    try { (void)PetFactory::create_pet(invalid); }
    catch (const std::runtime_error&) { rejected = true; }
    CHECK(rejected, "warm cache cannot bypass lineup validation");

    // Advance the cached skill through a real FSM; the other factory output is untouched.
    scenario::ScenarioBattle battle(scenario::make_party(second), scenario::make_party(second));
    battle.start();
    battle.submit_operation(0, BattleFsm::ActionType::SELECT_SKILL, 0);
    battle.submit_operation(1, BattleFsm::ActionType::NONE, 0);
    CHECK(battle.ctx().getPet(0).skills[0].pp < second.skills[0].pp, "the FSM charges only its own PP");
    CHECK_EQ(second.skills[0].pp, second.skills[0].maxPP, "the source slot was not consumed");

    auto& repository = official_data::OfficialDataStore::instance().repository();
    CHECK(repository.open_read_only(db), "reopen the same database path");
    const auto reopened = PetFactory::create_pet(message);
    CHECK(body(reopened) != body(second), "reopen invalidates old definitions even on the same path");

    auto& registry = EffectFactory::getInstance();
    const auto old_fn = registry.getEffect(6).logic;
    CHECK(old_fn, "effect fixture is registered");
    registry.registerEffect(6, nullptr, "definition cache regression");
    const auto unregistered = PetFactory::create_pet(message);
    registry.registerEffect(6, old_fn, "definition cache regression restore");
    const auto restored = PetFactory::create_pet(message);
    CHECK(body(unregistered) != body(reopened) && body(restored) != body(unregistered),
          "both unregister and restore invalidate the cached body");

    definition_cache::configure(64, true);
    std::array<std::future<ElfPet>, 8> workers;
    for (auto& worker : workers) {
        worker = std::async(std::launch::async, [&] { return PetFactory::create_pet(message); });
    }
    auto held = workers[0].get();
    for (std::size_t i = 1; i < workers.size(); ++i) {
        CHECK(body(workers[i].get()) == body(held), "concurrent factory workers observe one published body");
    }
    CHECK_EQ(skill_misses(), 5u, "each default definition is assembled only once under concurrent load");

    definition_cache::configure(1, true);
    const auto evicted = PetFactory::create_pet(message);
    const auto rebuilt = PetFactory::create_pet(message);
    CHECK(body(evicted) != body(rebuilt), "LRU eviction actually retires lookups");
    CHECK(!held.skills[0].rawEffectRecords().empty() && !evicted.skills[0].rawEffectRecords().empty(),
          "existing battle slots keep their definitions after eviction");
    definition_cache::configure(0);
    const auto off1 = PetFactory::create_pet(message);
    const auto off2 = PetFactory::create_pet(message);
    CHECK(body(off1) != body(off2), "baseline mode disables retention");

    // Reuse the audited bars from the Room shadow fixture, rather than stripping live effects.
    definition_cache::configure(64);
    std::array<BattlePetMessage, 6> side0{}, side1{};
    for (auto* party : {&side0, &side1}) for (auto& pet : *party) pet.pet_id = -1;
    side0[0].pet_id = 6;
    side0[0].chosen_skills_id = {20010, 10004, 10018, 10024, 10027};
    side1[0].pet_id = 12;
    side1[0].chosen_skills_id = {10037, 10001, 10008, 10009, 10033};
    const std::array robots{SeerRobotFactory::create_robot(side0), SeerRobotFactory::create_robot(side1)};
    LocalBattleControl control;
    const auto root = control.start(robots, 179);
    CHECK(root, root.error);
    const auto accesses = [] {
        std::uint64_t total = 0;
        for (const auto& row : definition_cache::statistics()) {
            if (row.id == -1) total += row.hits + row.misses;
        }
        return total;
    };
    const auto before_clone = accesses();
    const auto fork = control.clone(root.id);
    CHECK(fork, fork.error);
    CHECK_EQ(accesses(), before_clone, "cloning never re-enters the definition cache or factory");
    const auto active_pet = [&](LocalBattleControl::Id id) -> const ElfPet& {
        const auto& ctx = *control.context(id);
        return ctx.seerRobot[0].elfPets[ctx.on_stage[0]];
    };
    CHECK(body(active_pet(root.id)) == body(active_pet(fork.id)),
          "a factory-built root and its clone share the same immutable skill body");
    const int root_pp = active_pet(root.id).skills[0].pp;
    CHECK(control.submit(fork.id, 0, BattleCloneAction::SelectSkill).primary.ok, "clone accepts its first action");
    CHECK(control.submit(fork.id, 1, BattleCloneAction::Skip).primary.ok, "clone advances using its own action");
    CHECK_EQ(active_pet(fork.id).skills[0].pp, root_pp - 1, "only the clone spends PP");
    CHECK_EQ(active_pet(root.id).skills[0].pp, root_pp, "the root was not changed");

    auto* fault_connection = official_data::DefinitionCacheTestAccess::connection(repository);
    CHECK(fault_connection, "the failure fixture uses the real read-only connection");
    for (auto fault : {ReadDenial{"effect_info", "args_num"}, ReadDenial{"side_effect", "arg_count"},
                       ReadDenial{"custom_effect_programs", "unit_json"}}) {
        definition_cache::configure(64);
        CHECK_EQ(sqlite3_set_authorizer(fault_connection, deny_read, &fault), SQLITE_OK,
                 "interrupt an optional skill definition lookup");
        const auto fallback = PetFactory::create_pet(message);
        CHECK_EQ(sqlite3_set_authorizer(fault_connection, nullptr, nullptr), SQLITE_OK, "resume SQLite reads");
        CHECK(fault.denied > 0, "the optional query was actually rejected");
        const auto recovered = PetFactory::create_pet(message);
        CHECK(body(fallback) != body(recovered), "a fallback skill after SQL failure must not be retained");
        CHECK(body(recovered) == body(PetFactory::create_pet(message)),
              "the successful retry is cached even if an optional row is absent");
    }

    definition_cache::configure(64);
    ReadDenial learnset_fault{"monster_learnable_moves", "learning_lv"};
    CHECK_EQ(sqlite3_set_authorizer(fault_connection, deny_read, &learnset_fault), SQLITE_OK,
             "interrupt the learnset scan but not the kit predicates");
    bool incomplete_rejected = false;
    try { (void)PetFactory::create_pet(message); }
    catch (const std::runtime_error&) { incomplete_rejected = true; }
    CHECK_EQ(sqlite3_set_authorizer(fault_connection, nullptr, nullptr), SQLITE_OK, "resume learnset reads");
    CHECK(learnset_fault.denied > 0 && incomplete_rejected, "the failed scan cannot validate this lineup");
    const auto recovered = PetFactory::create_pet(message);
    CHECK(body(recovered) == body(PetFactory::create_pet(message)),
          "an incomplete move pool must not poison subsequent lineup validation");
}
