// Effect 1005: real 28011 [1005:2] restores up to half maximum HP and
// deals percent-value damage equal to the actual, not the nominal, heal.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 28011;
constexpr int kBasic = 10037;
constexpr int kMax = 1200;
constexpr int kNominal = kMax / 2;
constexpr int kMissing = 770;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 80, kMax);
    owner.hp() -= kMissing;
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 80, 2500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 80, 2500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

struct BeforeCast {
    int hp;
    int pp;
    std::size_t from;
    explicit BeforeCast(const BattleContext& ctx)
        : hp(pet(ctx, kOwner).hp()), pp(pet(ctx, kOwner).skills[0].pp), from(ctx.tape_.samples().size()) {}
};

void check_cast(const BattleContext& ctx, const BeforeCast& before, int target_slot, int target_hp, int healed) {
    fresh_decision(ctx);
    CHECK_EQ(ctx.on_stage[kFoe], target_slot, "the true effect targeted the actual opposing slot");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, before.pp - 1, "the original attribute carrier spent one PP");
    CHECK_EQ(pet(ctx, kOwner).hp(), before.hp + healed, "the actual self-heal is bounded by missing HP");
    CHECK_EQ(pet(ctx, kFoe).hp(), target_hp - healed, "foe HP loss equals actual self-heal, with no red segment");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], healed, "the round workspace records the actual amount restored");
    int restores = 0;
    int hits = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_HEAL_RESTORED) {
                CHECK(e.target == kOwner && e.amount == healed && hits == 0,
                      "the matching restoration was emitted before damage");
                ++restores;
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE) {
                CHECK(e.actor == kOwner && e.target == kFoe && e.amount == healed && restores == 1 &&
                          e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE),
                      "only the equal actual value is dealt as pink percent-value damage after healing");
                ++hits;
            }
        }
    }
    CHECK_EQ(restores, healed > 0 ? 1 : 0, "full HP emits no actual heal");
    CHECK_EQ(hits, healed > 0 ? 1 : 0, "full HP emits no equivalent hit");
}

void first_cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1005, {2});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && !move.must_hit && move.accuracy == 95 &&
              move.priority == 0 && move.maxPP == 10, "the full original DB carrier retains its accuracy and PP");
    const BeforeCast before(ctx);
    CHECK_EQ(kMax - before.hp, kMissing, "initial missing HP exceeds the nominal half-heal");
    const int hp = pet(ctx, kFoe).hp();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_cast(ctx, before, 0, hp, kNominal);
}

void test_equal_heal() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    first_cast(mother);
    first_cast(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same post-restoration state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto& hit = replay.last_landed_hit[kFoe][0];
    CHECK(hit.valid && hit.actor == kOwner && hit.amount == kNominal &&
              hit.kind == static_cast<int>(DamageKind::PERCENT_VALUE),
          "1005 clone materialized the equal-heal percent-value landed record");
    parked.matches(replay, "the branch retained the exact restoration and equal-value hit");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const BeforeCast sibling_before(other);
    const int old_hp = pet(other, kFoe).hp();
    const int new_hp = other.seerRobot[kFoe].elfPets[1].hp();
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    check_cast(other, sibling_before, 1, new_hp, kMissing - kNominal);
    CHECK_EQ(other.seerRobot[kFoe].elfPets[0].hp(), old_hp, "a different target in the sibling receives only the clamped amount");
    parked.matches(root, "the sibling did not change source HP, PP or events");
    parked.matches(replay, "the active target in the other fork was unchanged");
    const Checkpoint sibling_parked(other);
    for (int healed : {kMissing - kNominal, 0}) {
        const BeforeCast before(replay);
        const int target_hp = pet(replay, kFoe).hp();
        const Checkpoint before_direct(direct.context());
        submit(*fork, kOwner, Action::SelectSkill);
        submit(*fork, kFoe, Action::Skip);
        before_direct.matches(direct.context(), "fork inputs did not advance the direct control");
        parked.matches(root, "the original hit and HP remain parked");
        sibling_parked.matches(other, "the alternate target and HP stay independent");
        submit(direct, kOwner, Action::SelectSkill);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "same-seed real inputs reconcile HP, PP, statuses, buckets, RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        check_cast(replay, before, 0, target_hp, healed);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_equal_heal();
}
