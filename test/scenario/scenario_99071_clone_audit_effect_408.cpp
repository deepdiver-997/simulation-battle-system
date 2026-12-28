// Effect 408: real 15229 [408:2,150] opens a typed [start,end) window
// and installs one audited REDUCE_FLAT descriptor. The descriptor consults
// the current battle's storage, never storage captured from the source.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Window = std::pair<int, int>;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 15229;
constexpr int kBasic = 10037;
constexpr int kKey = 408000 + kOwner;
constexpr int kRounds = 2;
constexpr int kReduce = 150;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 90, 5000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 150, 90, 5000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 500, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Window window(const BattleContext& ctx) {
    CHECK_EQ(ctx.plugin_storage.size(), 1u, "408 clone materialized its typed pair in plugin_storage");
    const auto it = ctx.plugin_storage.find(kKey);
    CHECK(it != ctx.plugin_storage.end(), "the original 408 key owns the window");
    const auto* value = storage_cast<Window>(&it->second);
    CHECK(value, "the exact pair<int,int> survives cloning, not an opaque replacement");
    return *value;
}

struct Snapshot {
    nlohmann::json state;
    StateTape tape;
    explicit Snapshot(const BattleContext& ctx) : state(nlohmann::json::parse(ctx.getFullStateJson())), tape(ctx.tape_) {
        state.erase("uuid");
        const auto [start, end] = window(ctx);
        state["testWindow"] = {start, end};
        state["testRng"] = {ctx.rng().state(), ctx.rng().draw_count()};
        state["testInputs"] = ctx.operation_collected;
        state["testTimers"] = ctx.abnormal_status_end_round;
        state["testPipelineEpoch"] = ctx.pipeline_valid_id;
        for (const auto& robot : ctx.seerRobot) {
            for (const auto& p : robot.elfPets) {
                CHECK(p.on_stage_storage.empty() && p.soulmark_storage.empty(), "no scenario-only or opaque pet state");
            }
        }
        for (const auto* bucket : {&ctx.skills_effects, &ctx.soul_mark_effects, &ctx.suit_effects,
                                   &ctx.passive_effects, &ctx.updater_effects}) {
            auto entries = nlohmann::json::array();
            for (const auto& [timing, sides] : bucket->all()) {
                for (int side = 0; side < 2; ++side) {
                    for (const auto& [key, node] : sides[side]) {
                        const auto& e = *node.getEffect();
                        entries.push_back({static_cast<int>(timing), side, key, e.id, node.owner(), node.source_id_,
                                           node.valid_id_, node.once_, static_cast<int>(node.scope_),
                                           node.getRegisteredRound(), node.getDurationRounds(), e.args.owned_int_args});
                    }
                }
            }
            std::sort(entries.begin(), entries.end());
            state["testBuckets"].push_back({bucket->active_round_count(0), bucket->active_round_count(1),
                                            std::move(entries)});
        }
        CHECK(!tape.overflowed(), "state tape must be complete");
    }
    void matches(const BattleContext& ctx, const char* label) const {
        const Snapshot other(ctx);
        CHECK(other.state == state, label << ": " << nlohmann::json::diff(state, other.state).dump());
        CHECK(other.tape.samples() == tape.samples() && other.tape.next_seq() == tape.next_seq(), label << ": tape differs");
    }
};

int raw_hit(const BattleContext& ctx) {
    const int base = ctx.ws.guard_detect_damage[kOwner];
    CHECK(ctx.ws.guard_detect_happened[kOwner] && base > kReduce, "the true red hit is strong enough to measure flat reduction");
    return base;
}

int prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 408, {kRounds, kReduce});
    CHECK(move.id == kMove && move.accuracy == 95 && !move.must_hit && move.type == SkillType::Special,
          "the real DB attack and its exact 408 payload are unmodified");
    const int start = ctx.roundCount;
    const int hp = pet(ctx, kOwner).hp();
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && ctx.ws.preemptive_right == PreemptiveRight::SEER_ROBOT_1,
          "the live carrier acted before the incoming hit");
    CHECK_EQ(hp - pet(ctx, kOwner).hp(), raw_hit(ctx) - kReduce, "the cast round already reduced the real hit by 150");
    CHECK((window(ctx) == Window{start, start + kRounds} && ctx.roundCount == start + 1),
          "the original next decision is inside the typed two-round window");
    return start;
}

void test_mitigation() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int start = prepare(mother);
    CHECK_EQ(prepare(direct), start, "same-seed control established the same two-round window");
    const auto& root = mother.context();
    const Snapshot parked(root);
    parked.matches(direct.context(), "same-seed direct play reached the pair and pipeline decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(window(replay) == window(root), "the exact authoritative start/end pair is retained");
    parked.matches(replay, "branch starts with the same nondefault window and resolved history");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int other_hp = other.seerRobot[kOwner].elfPets[1].hp();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.pipeline_valid_id[kOwner] != root.pipeline_valid_id[kOwner],
          "only the sibling switched and invalidated its ON_STAGE pipeline epoch");
    CHECK_EQ(other_hp - pet(other, kOwner).hp(), raw_hit(other), "switching does not transfer the reduction to the reserve");
    parked.matches(root, "the other branch did not change source HP, typed window or epoch");
    parked.matches(replay, "the active branch did not inherit the sibling's invalid epoch");
    const Snapshot sibling_parked(other);

    const auto both = [&](Action owner, bool mitigated) {
        const int hp = pet(replay, kOwner).hp();
        const Snapshot before(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, Action::SelectSkill);
        fresh_decision(replay);
        before.matches(direct.context(), "the fork did not advance the direct control");
        parked.matches(root, "consuming a round or refreshing a window did not mutate the original pair");
        sibling_parked.matches(other, "the switched sibling stayed independent");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, Action::SelectSkill);
        fresh_decision(direct.context());
        CHECK_EQ(hp - pet(replay, kOwner).hp(), raw_hit(direct.context()) - (mitigated ? kReduce : 0),
                 "408 clone applied the real flat mitigation from damage_pipeline_");
        Snapshot(direct.context()).matches(replay, "direct play agrees on exact HP, PP, epochs, storage, RNG and tape");
    };
    both(Action::Skip, true);
    CHECK_EQ(replay.roundCount, start + kRounds, "the next decision marks the exclusive end");
    both(Action::Skip, false);
    const int refresh = replay.roundCount;
    both(Action::SelectSkill, true);
    CHECK((window(replay) == Window{refresh, refresh + kRounds}), "actual recast refreshed the original slot without stacking reduction");
    both(Action::Skip, true);
    both(Action::Skip, false);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_mitigation();
}
