// Effect 883: original 34898 [883:10,30] accumulates a capped pool on real
// hits and uses an on-enter watcher to drain it into the next opposing pet.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 34898, kBasic = 10037;
constexpr int kPoolKey = 88300001 + kOwner, kArmedKey = 88300002 + kOwner;
constexpr int kHp = 3500, kCap = 30;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kHp);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 180, 100, kHp);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kHp);
    const auto alternate = scenario::make_pet(4, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 4000);
    const auto third = scenario::make_pet(5, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 70, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, alternate, third, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int max_hp(const BattleContext& ctx, int slot) {
    return ctx.seerRobot[kFoe].elfPets[slot].numericalBase[NumericalPropertyIndex::HP];
}

void check_pool(const BattleContext& ctx, int pct) {
    CHECK(battle_int_slot(ctx, kPoolKey) == pct && battle_int_slot(ctx, kArmedKey) == 1,
          "883 clone materialized the actual integer pool and persistent watcher arm flag");
}

void attack(auto& battle, int pct) {
    const auto& ctx = battle.context();
    const int hp = pet(ctx, kFoe).hp();
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const int slot = ctx.on_stage[kFoe];
    const int maximum = max_hp(ctx, slot);
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && pet(ctx, kOwner).skills[0].pp == pp - 1,
          "the original carrier actually hit and used one PP");
    CHECK_EQ(max_hp(ctx, slot), maximum, "the pool never reduces the current target retroactively on a hit");
    check_pool(ctx, pct);
}

void prepare(Source& battle) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 883, {10, kCap});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.accuracy == 95 && !move.must_hit,
          "the original hit, PP and accuracy behavior stays intact");
    CHECK(!battle_int_slot(ctx, kPoolKey) && !battle_int_slot(ctx, kArmedKey), "no pool or watcher flag before a real hit");
    for (int pct : {10, 20, 30, 30}) attack(battle, pct);
}

void enter(auto& battle, int slot, int pct) {
    const auto& ctx = battle.context();
    const int maximum = max_hp(ctx, slot);
    const int hp = ctx.seerRobot[kFoe].elfPets[slot].hp();
    const int expected = maximum * (100 - pct) / 100;
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::Skip);
    submit(battle, kFoe, Action::ChoosePet, slot);
    fresh_decision(ctx);
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_ENTER_STAGE && ev.actor == kFoe;
    }), 1, "the new target really entered through the FSM");
    CHECK_EQ(ctx.on_stage[kFoe], slot, "the intended opposing pet entered");
    CHECK_EQ(max_hp(ctx, slot), expected, "883 cloned live watcher applies the exact pending pool to the genuinely entering pet");
    CHECK_EQ(pet(ctx, kFoe).hp(), std::min(hp, expected), "actual entry HP is capped by its new maximum");
    check_pool(ctx, 0);
}

void test_pool() {
    Source mother(fixture(), 1235u);
    Source direct(fixture(), 1235u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    CHECK(root.event_center_.watchers().size() == 1, "only the original 883 entry listener is installed at the fork");
    const int watcher = root.event_center_.watchers().begin()->first;
    CHECK(watcher > 0, "the actual entry listener has a stable handle");
    const StoredCheckpoint parked(root);
    parked.matches(direct.context(), "real capped pool and active watcher were established in two independent games");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_pool(replay, kCap);
    parked.matches(replay, "a successful clone preserves the exact pending capped pool");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the alternate branch switched the original effect owner");
    check_pool(other, kCap);
    enter(*sibling, 2, kCap);
    CHECK(max_hp(other, 1) == 4000 && max_hp(other, 2) == 2100,
          "the TEAM watcher survived its caster's switch and consumed on the different opposing target only");
    parked.matches(root, "the alternate entry cannot spend the original pool");
    parked.matches(replay, "the alternate entry did not alter the replay's untouched pool");
    const StoredCheckpoint switched(other);

    const auto matched = [&](auto play) {
        const StoredCheckpoint control(direct.context());
        play(*fork);
        control.matches(direct.context(), "the cloned next action cannot advance direct play");
        parked.matches(root, "consumption or rearm cannot alter the parked original pool");
        switched.matches(other, "only replay is allowed to change its remaining pool or targets");
        play(direct);
        StoredCheckpoint(direct.context()).matches(replay, "HP maxima, live HP, PP, stages, buckets, RNG, storage and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    };
    matched([](auto& battle) { enter(battle, 1, kCap); });
    matched([](auto& battle) { enter(battle, 0, 0); });
    matched([](auto& battle) { attack(battle, 10); });
    matched([](auto& battle) { enter(battle, 2, 10); });
    CHECK(max_hp(replay, 1) == 2800 && max_hp(replay, 2) == 2700 && max_hp(root, 2) == 3000,
          "distinct branch targets preserve the successive independent percentage reductions");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_pool();
}
