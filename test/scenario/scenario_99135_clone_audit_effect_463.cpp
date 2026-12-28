// Effect 463: real singleton carriers 22111 [3,150] and 27998 [3,200].
// A recast refreshes the half-open window, not the first registered amount.
// The pair and the ON_STAGE red-damage descriptor must each survive cloning.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Window = std::pair<int, int>;
constexpr int kOwner = 0, kFoe = 1, kKey = 463000 + kOwner;
constexpr int kLow = 22111, kHigh = 27998, kBasic = 10037;
constexpr int kRounds = 3, kLowReduce = 150, kHighReduce = 200;
constexpr int kHp = 8000;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kLow, kHigh, kBasic, kBasic, kBasic}, 200, 90, kHp);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kLow, kHigh, kBasic, kBasic, kBasic}, 150, 90, kHp);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 650, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const Window* find_window(const BattleContext& ctx) {
    const auto entry = ctx.plugin_storage.find(kKey);
    return entry == ctx.plugin_storage.end() ? nullptr : storage_cast<Window>(&entry->second);
}

Window window(const BattleContext& ctx) {
    const auto* value = find_window(ctx);
    CHECK(value && ctx.plugin_storage.size() == 1u, "463 uses exactly one real typed pair<int,int>");
    return *value;
}

struct Snapshot {
    nlohmann::json state;
    StateTape tape;
    explicit Snapshot(const BattleContext& ctx) : state(nlohmann::json::parse(ctx.getFullStateJson())), tape(ctx.tape_) {
        state.erase("uuid");
        const auto [begin, end] = window(ctx);
        state["test463Window"] = {begin, end};
        state["testEpoch"] = {ctx.pipeline_valid_id[kOwner], ctx.pipeline_valid_id[kFoe]};
        state["testRng"] = {ctx.rng().state(), ctx.rng().draw_count()};
        CHECK(!tape.overflowed(), "complete comparison tape");
    }
    void matches(const BattleContext& ctx, const char* label) const {
        const Snapshot actual(ctx);
        CHECK(actual.state == state, label << ": " << nlohmann::json::diff(state, actual.state).dump());
        CHECK(actual.tape.samples() == tape.samples() && actual.tape.next_seq() == tape.next_seq(), label << ": tape differs");
    }
};

void check_carriers(const BattleContext& ctx) {
    for (int slot = 0; slot < 2; ++slot) {
        const auto& body = ctx.seerRobot[kOwner].elfPets[slot];
        const auto& low = body.skills[0];
        const auto& high = body.skills[1];
        check_native(low, 463, {kRounds, kLowReduce});
        check_native(high, 463, {kRounds, kHighReduce});
        CHECK(low.id == kLow && low.type == SkillType::Attribute && low.power == 0 && low.accuracy == 100 && low.must_hit &&
              high.id == kHigh && high.type == SkillType::Attribute && high.power == 0 && high.accuracy == 95 && !high.must_hit,
              "both complete singleton carriers retain their real hit rules and parameters");
    }
}

int play(auto& battle, Action action, int index, int reduction, const char* damage_label, int direct_raw = 0) {
    const auto& ctx = battle.context();
    const int slot = action == Action::ChoosePet ? index : ctx.on_stage[kOwner];
    const auto& target = ctx.seerRobot[kOwner].elfPets[slot];
    const int before = target.hp();
    const int foe_pp = pet(ctx, kFoe).skills[0].pp;
    const auto begin = ctx.tape_.samples().size();
    const auto previous_epoch = ctx.pipeline_valid_id[kOwner];
    const int owner_pp = action == Action::SelectSkill ? target.skills[index].pp : 0;
    submit(battle, kOwner, action, index);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.on_stage[kOwner], slot, "the hit targeted the expected active slot");
    if (action == Action::ChoosePet) {
        CHECK(ctx.pipeline_valid_id[kOwner] != previous_epoch, "real switching invalidates the old ON_STAGE descriptor");
    } else {
        CHECK_EQ(ctx.pipeline_valid_id[kOwner], previous_epoch, "a non-switch preserves the mitigation epoch");
    }
    if (action == Action::SelectSkill) {
        CHECK_EQ(target.skills[index].pp, owner_pp - 1, "the full original attribute move spends PP");
    }
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, foe_pp - 1, "the genuine foe attack spends PP");
    const int raw = ctx.ws.guard_detect_damage[kOwner];
    const int expected_raw = direct_raw ? direct_raw : raw;
    CHECK_EQ(before - target.hp(), expected_raw - reduction, damage_label);
    CHECK(ctx.ws.guard_detect_happened[kOwner] && raw == expected_raw && raw > kHighReduce,
          "real red base matches control and is high enough to distinguish 150 from 200");
    const int actual = before - target.hp();
    CHECK_EQ(count_events(ctx, begin, [](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner;
    }), 1, "exactly one incoming damage event");
    CHECK_EQ(count_events(ctx, begin, [&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount == actual;
    }), 1, "actual damage event is NORMAL red for precisely the HP debit");
    return raw;
}

int arm(Source& battle, int index, int reduce) {
    const auto& ctx = battle.context();
    CHECK(ctx.plugin_storage.empty(), "no mitigation window before any genuine cast");
    const int start = ctx.roundCount;
    play(battle, Action::SelectSkill, index, reduce, "cast round already applies the first carrier's exact amount");
    CHECK((window(ctx) == Window{start, start + kRounds} && ctx.roundCount == start + 1),
          "genuine cast established the exact nondefault three-round window");
    return start;
}

void test_clone() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto& root = mother.context();
    check_carriers(root);
    const int start = arm(mother, 0, kLowReduce);
    CHECK_EQ(arm(direct, 0, kLowReduce), start, "independent same-seed duel established the same cast");
    const Snapshot parked(root);
    parked.matches(direct.context(), "independently reached original 150-point cast decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto* copied = find_window(replay);
    CHECK((copied && *copied == Window{start, start + kRounds}), "463 clone materialized the original typed window pair");
    parked.matches(replay, "full materialized decision matches source");

    const auto matched = [&](Action action, int index, int reduction, const char* damage_label) {
        const Snapshot branch_before(replay);
        const int direct_raw = play(direct, action, index, reduction, damage_label);
        branch_before.matches(replay, "the independent control did not advance replay");
        const Snapshot control(direct.context());
        play(*fork, action, index, reduction, damage_label, direct_raw);
        parked.matches(root, "replay did not advance the source or refresh its window");
        control.matches(direct.context(), "replay did not advance direct independent control");
        control.matches(replay, "exact HP, PP, epochs, window, RNG and damage tape match direct play");
    };
    matched(Action::Skip, 0, kLowReduce, "463 clone applied the original flat mitigation from damage_pipeline_");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Snapshot replay_parked(replay);
    const auto other_refresh = other.roundCount;
    play(*sibling, Action::SelectSkill, 1, kLowReduce, "200-point carrier refreshes without replacing or stacking the first 150");
    CHECK((window(other) == Window{other_refresh, other_refresh + kRounds}), "only sibling refreshed its physical pair");
    const int benched_hp = pet(other, kOwner).hp();
    play(*sibling, Action::ChoosePet, 1, 0, "active duration does not transfer through a switch");
    CHECK((window(other) == Window{other_refresh, other_refresh + kRounds}), "switch leaves the original side window in storage");
    CHECK_EQ(other.seerRobot[kOwner].elfPets[0].hp(), benched_hp, "the benched original took no reserve damage");
    play(*sibling, Action::SelectSkill, 0, 0, "refresh after switch does not install a new descriptor");
    play(*sibling, Action::ChoosePet, 0, 0, "returning to the original pet does not restore the invalidated descriptor");
    parked.matches(root, "sibling refresh and rotation left the mother unchanged");
    replay_parked.matches(replay, "sibling refresh and rotation left replay unchanged");
    const Snapshot switched(other);

    const int refresh = replay.roundCount;
    matched(Action::SelectSkill, 1, kLowReduce, "200-point cast still refreshes the replay's first 150-point mitigation");
    CHECK((window(replay) == Window{refresh, refresh + kRounds}), "real recast shifts the exact start and exclusive end");
    matched(Action::Skip, 0, kLowReduce, "refresh extends mitigation to the first round beyond the original window");
    matched(Action::Skip, 0, kLowReduce, "mitigation still applies immediately before the refreshed end");
    CHECK_EQ(replay.roundCount, refresh + kRounds, "replay reached the exclusive refreshed end");
    matched(Action::Skip, 0, 0, "the first round at the exclusive end has no mitigation");
    const int reopen = replay.roundCount;
    matched(Action::SelectSkill, 1, kLowReduce, "refreshed after expiry, still using the first registered 150");
    CHECK((window(replay) == Window{reopen, reopen + kRounds}), "post-expiry cast reopens the exact interval without stacking");
    switched.matches(other, "the independently rotated branch stayed unchanged through the replay continuation");
}

void test_reverse_registration() {
    Source battle(fixture(), kSeed);
    arm(battle, 1, kHighReduce);
    const int refresh = battle.context().roundCount;
    play(battle, Action::SelectSkill, 0, kHighReduce, "if 200 is registered first, the later real 150 leaves 200 intact");
    CHECK((window(battle.context()) == Window{refresh, refresh + kRounds}), "reverse refresh updates duration only");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
    test_reverse_registration();
}
