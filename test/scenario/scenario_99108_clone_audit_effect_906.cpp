// Effect 906: real 31802 [906:20,10,40] stores its ramp on the active
// pet. The real switch lifecycle clears that pet-local counter on leaving.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kEffect = 906;
constexpr int kMove = 31802;
constexpr int kBasic = 10037;
constexpr int kMax = 4000;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 105, kMax);
    const auto owner_reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, kMax);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto foe_reserve = scenario::make_pet(4, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, owner_reserve, empty, empty, empty, empty}),
            SeerRobot({foe, foe_reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int count(const ElfPet& pet) {
    const auto it = pet.on_stage_storage.find(kEffect);
    if (it == pet.on_stage_storage.end()) {
        CHECK(pet.on_stage_storage.empty(), "unexpected unrelated pet storage");
        return 0;
    }
    CHECK_EQ(pet.on_stage_storage.size(), 1u, "only the real active-pet ramp key is in this fixture's storage");
    const auto* value = storage_cast<int>(&it->second);
    CHECK(value && *value > 0, "the actual ramp count is a positive typed int, not opaque state");
    return *value;
}

struct Snapshot {
    nlohmann::json state;
    StateTape tape;
    explicit Snapshot(const BattleContext& ctx) : state(nlohmann::json::parse(ctx.getFullStateJson())), tape(ctx.tape_) {
        state.erase("uuid");
        state["testInputs"] = ctx.operation_collected;
        state["testRng"] = {ctx.rng().state(), ctx.rng().draw_count()};
        state["testTimers"] = ctx.abnormal_status_end_round;
        CHECK(ctx.plugin_storage.empty(), "906 uses only the actual pet-local key, not battle storage");
        for (const auto& robot : ctx.seerRobot) {
            for (const auto& p : robot.elfPets) {
                CHECK(p.soulmark_storage.empty(), "the fixture has no unrelated soul storage");
                state["testOwnerCounters"].push_back(count(p));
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
            state["testBuckets"].push_back({bucket->active_round_count(0), bucket->active_round_count(1), std::move(entries)});
        }
        CHECK(!tape.overflowed(), "state tape must be complete");
    }
    void matches(const BattleContext& ctx, const char* label) const {
        const Snapshot other(ctx);
        CHECK(other.state == state, label << ": " << nlohmann::json::diff(state, other.state).dump());
        CHECK(other.tape.samples() == tape.samples() && other.tape.next_seq() == tape.next_seq(), label << ": tape differs");
    }
};

struct Probe {
    int hp;
    int pp;
    std::size_t from;
    Probe(const BattleContext& ctx, int target)
        : hp(ctx.seerRobot[kFoe].elfPets[target].hp()), pp(pet(ctx, kOwner).skills[0].pp), from(ctx.tape_.samples().size()) {}
};

void check_hit(const BattleContext& ctx, const Probe& before, int target, int uses, int percent) {
    fresh_decision(ctx);
    CHECK_EQ(count(pet(ctx, kOwner)), uses, "the exact active-pet count advances once per actual carrier hit");
    CHECK_EQ(ctx.on_stage[kFoe], target, "the actual target slot agrees with the fixture choice");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, before.pp - 1, "the authentic DB move spent a PP");
    const int expected = kMax * percent / 100;
    int red = 0, pink = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
            else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::PERCENT) && e.amount == expected && red == 0,
                      "the actual percentage damage is correctly sized and precedes red");
                ++pink;
            }
        }
    }
    CHECK(red > 0 && pink == 1, "both red and percentage segments genuinely landed");
    CHECK_EQ(pet(ctx, kFoe).hp(), before.hp - red - expected, "real target HP reconciles the rounded percent and red segments");
}

void cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, kEffect, {20, 10, 40});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.accuracy == 95 && !move.must_hit,
          "the original full 31802 carrier retains its accuracy and exact percent ramp");
    const Probe before(ctx, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_hit(ctx, before, 0, 1, 20);
}

void test_pet_counter() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother);
    cast(direct);
    const auto& root = mother.context();
    const Snapshot parked(root);
    parked.matches(direct.context(), "direct play reached the same real nonzero pet counter");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(count(pet(replay, kOwner)), 1, "906 clone materialized the actual on-stage pet counter");
    parked.matches(replay, "the clone preserved the genuine first percent hit and exact pet-local storage");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    for (int own_slot : {1, 0}) {
        submit(*sibling, kOwner, Action::ChoosePet, own_slot);
        submit(*sibling, kFoe, Action::Skip);
        fresh_decision(other);
        CHECK(count(other.seerRobot[kOwner].elfPets[0]) == 0 && other.on_stage[kOwner] == own_slot,
              "the real switch lifecycle clears the leaving pet's own count, including after re-entry");
        parked.matches(root, "a real sibling switch did not erase the original counter");
        parked.matches(replay, "a real sibling switch did not erase replay's counter");
    }
    const Probe sibling_before(other, 0);
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::Skip);
    check_hit(other, sibling_before, 0, 1, 20);
    const Snapshot switched(other);
    for (const auto [target, uses, percent] : std::array<std::array<int, 3>, 3>{{{0, 2, 30}, {1, 3, 40}, {1, 4, 40}}}) {
        const Probe before(replay, target);
        const auto action = replay.on_stage[kFoe] == target ? Action::Skip : Action::ChoosePet;
        const Snapshot control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill);
        submit(*fork, kFoe, action, target);
        check_hit(replay, before, target, uses, percent);
        control.matches(direct.context(), "the fork cannot write to independent direct play");
        parked.matches(root, "later real hits did not increment the original active-pet counter");
        switched.matches(other, "the sibling's explicitly reset counter stayed independent");
        submit(direct, kOwner, Action::SelectSkill);
        submit(direct, kFoe, action, target);
        Snapshot(direct.context()).matches(replay, "same real moves give identical typed per-pet counters, HP, PP, RNG, buckets and tape");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_pet_counter();
}
