// Effect 9: full 10074 [9:20,80] grows in actual repeated uses, not
// simply by round number. The DB loader appends the genuine move ID.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 10074, kBasic = 10037;
constexpr int kKey = 900000 + kOwner * 3;
constexpr int kBase = 40, kCap = 80;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_counter(const BattleContext& ctx, int count, int seq) {
    CHECK(battle_int_slot(ctx, kKey) == seq && battle_int_slot(ctx, kKey + 1) == kMove &&
              battle_int_slot(ctx, kKey + 2) == count,
          "9 clone materialized the true typed sequence, skill ID and consecutive-use count");
}

void cast(auto& battle, int count) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const int hp = pet(ctx, kFoe).hp();
    const int pp = move.pp;
    const int seq = ctx.skill_use_seq[kOwner];
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && move.pp == pp - 1, "the original move performed a genuine red hit and spent PP");
    CHECK_EQ(ctx.skill_use_seq[kOwner], seq + 1, "only an executed move incremented the original skill-use counter");
    CHECK_EQ(ctx.ws.skill_power_view[kOwner].value, std::min(kBase + 20 * (count - 1), kCap),
             "the current real hit has the exact original stepped/capped power view");
    CHECK_EQ(hp - pet(ctx, kFoe).hp(), ctx.ws.raw_attack_damage[kOwner], "the scaled power drove the genuine red hit");
    check_counter(ctx, count, seq + 1);
}

void prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 9, {20, 80, kMove});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == kBase && move.accuracy == 100 &&
              !move.must_hit && move.priority == 0, "the complete DB carrier retains natural hit rules and appended original move ID");
    cast(source, 1);
    cast(source, 2);
}

void test_growth() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const int last = root.skill_use_seq[kOwner];
    const StoredCheckpoint parked(root);
    parked.matches(direct.context(), "same-seed direct play reached the actual second consecutive use");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.skill_use_seq[kOwner], last, "9 clone materialized the real use sequence that preserves the streak");
    check_counter(replay, 2, last);
    parked.matches(replay, "replay inherits current ramp, raw HP, PP, RNG and three actual integer slots");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.skill_use_seq[kOwner] == last + 1 && other.on_stage[kFoe] == 1 &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root, kFoe).hp(),
          "only the alternate branch executed a different move against a different opponent");
    cast(*sibling, 1);
    parked.matches(root, "the alternate move did not reset the source's ramp");
    parked.matches(replay, "the alternate move did not reset replay's ramp");
    const StoredCheckpoint switched(other);

    const auto matched = [&](auto play) {
        const StoredCheckpoint before(direct.context());
        play(*fork);
        before.matches(direct.context(), "the fork did not advance independent direct play");
        parked.matches(root, "new ramp steps did not change the original parked battle");
        switched.matches(other, "the alternate reset and target remained isolated");
        play(direct);
        StoredCheckpoint(direct.context()).matches(replay, "real HP, PP, stages, storage, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    matched([&](auto& battle) {
        submit(battle, kOwner, Action::Skip);
        submit(battle, kFoe, Action::Skip);
        const auto& ctx = battle.context();
        fresh_decision(ctx);
        CHECK_EQ(ctx.skill_use_seq[kOwner], last, "an actual skip does not count as a used move");
        check_counter(ctx, 2, last);
    });
    matched([](auto& battle) { cast(battle, 3); });
    matched([](auto& battle) { cast(battle, 4); });
    matched([](auto& battle) {
        const auto& ctx = battle.context();
        const int seq = ctx.skill_use_seq[kOwner];
        submit(battle, kOwner, Action::SelectSkill, 1);
        submit(battle, kFoe, Action::Skip);
        fresh_decision(ctx);
        CHECK_EQ(ctx.skill_use_seq[kOwner], seq + 1, "an actual different skill breaks the consecutive sequence");
    });
    matched([](auto& battle) { cast(battle, 1); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_growth();
}
