// Effect 87: real move 20608 has sole [87]. It restores the owner's
// finite PP and leaves the unlimited sentinel alone, before spending its use.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 20608;
constexpr int kBasic = 10037;
constexpr int kFirstFinite = 1;
constexpr int kOtherFinite = 2;
constexpr int kInfinite = 4;
constexpr std::array<int, 5> kInitial{3, 2, 4, 0, -1};
using Pp = std::array<int, 5>;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 2000);
    for (std::size_t i = 0; i < kInitial.size(); ++i) owner.skills[i].pp = kInitial[i];
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 2000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& caster(const BattleContext& ctx) { return ctx.seerRobot[kOwner].elfPets[0]; }

Pp current(const BattleContext& ctx) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = caster(ctx).skills[i].pp;
    return result;
}

Pp full_after_use(const BattleContext& ctx) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = caster(ctx).skills[i].maxPP;
    --result[0];
    result[kInfinite] = -1;
    return result;
}

void cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = caster(ctx).skills[0];
    check_native(move, 87, {});
    CHECK(move.id == kMove && move.must_hit && move.type == SkillType::Attribute, "use the actual DB restoration skill");
    CHECK(current(ctx) == kInitial, "start with real nonmaximal PP, including finite zero and unlimited");
    const int own_hp = caster(ctx).hp();
    const int foe_hp = ctx.getPet(kFoe).hp();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(current(ctx) == full_after_use(ctx), "all finite slots restored, and the restore skill spent one PP after restoring");
    CHECK(caster(ctx).hp() == own_hp && ctx.getPet(kFoe).hp() == foe_hp, "PP restoration does not deal damage or restore HP");
}

void test_restore() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int before_restore_pp = caster(mother.context()).skills[kFirstFinite].pp;
    CHECK_EQ(before_restore_pp, 2, "capture the true pre-restore value");
    cast(mother);
    cast(direct);
    const auto& ctx = mother.context();
    const auto restored = full_after_use(ctx);
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "direct play reached the restored roster with the same seed");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(caster(replay).skills[kFirstFinite].pp, restored[kFirstFinite], "87 clone materialized the restored finite PP slot");
    CHECK(current(replay) == restored, "all copied slots, including the sentinel, agree");
    parked.matches(replay, "the branch starts on the post-restore decision");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::SelectSkill, kOtherFinite);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(sibling->context());
    CHECK_EQ(caster(sibling->context()).skills[kOtherFinite].pp, restored[kOtherFinite] - 1, "only the sibling used the other slot");
    parked.matches(ctx, "sibling did not spend a source use");
    parked.matches(replay, "sibling did not spend a fork use");
    const Checkpoint sibling_parked(sibling->context());
    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "the fork cannot advance the direct control");
        parked.matches(ctx, "the restored original roster remains parked");
        sibling_parked.matches(sibling->context(), "the different PP spend stays in its sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same real inputs produce the same restored or consumed PP");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(kOwner, Action::SelectSkill, kFirstFinite);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK_EQ(caster(replay).skills[kFirstFinite].pp, restored[kFirstFinite] - 1, "the replay spent one real attack use");
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    CHECK(current(replay) == restored, "the repeat restoration again reaches authentic PP maxima and the unchanged sentinel");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_restore();
}
