// Effect 833: real 18290 [833:4] uses the existing cast-round bridge
// to drain a surviving foe at OLD_ROUND_END_1, not during the red hit.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 18290;
constexpr int kBasic = 10037;
constexpr int kMax = 3000;
constexpr int kDrain = kMax / 4;

std::array<SeerRobot, 2> fixture(bool lethal = false) {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() = 1000;
    auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    if (lethal) foe.hp() = 1;
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, lethal ? empty : reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Probe {
    int hp;
    int foe_hp;
    std::size_t from;
    Probe(const BattleContext& ctx, int target)
        : hp(pet(ctx, kOwner).hp()), foe_hp(ctx.seerRobot[kFoe].elfPets[target].hp()), from(ctx.tape_.samples().size()) {}
};

void check_result(const BattleContext& ctx, const Probe& before, bool drain) {
    fresh_decision(ctx);
    int fixed = 0, red = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
            else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::FIXED) && e.amount == kDrain && red > 0 &&
                          e.state == static_cast<int>(State::BATTLE_OLD_ROUND_END_1),
                      "the exact delayed drain landed at the original later timing, after red damage");
                ++fixed;
            }
        }
    }
    CHECK_EQ(fixed, drain ? 1 : 0, "no prior cast repeats its one-round drain");
    CHECK_EQ(red > 0, drain, "the actual active carrier hit performs the red segment");
    CHECK_EQ(pet(ctx, kFoe).hp(), before.foe_hp - red - fixed * kDrain, "actual HP reconciles the settled damage segments");
    const int heal = std::min(kMax - before.hp, fixed * kDrain);
    CHECK_EQ(pet(ctx, kOwner).hp(), before.hp + heal, "the original delayed nominal drain actually healed the user");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], heal, "the measured actual late recovery is in the work space");
}

void cast(Source& source, bool lethal) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 833, {4});
    CHECK(move.id == kMove && move.must_hit && move.accuracy == 95 && move.type == SkillType::Physical,
          "use the original DB carrier untouched");
    const Probe before(ctx, 0);
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    CHECK_EQ(move.pp, pp - 1, "the authentic move paid a PP");
    if (lethal) {
        CHECK(ctx.finish_flag && ctx.seerRobot[kFoe].elfPets[0].hp() == 0 && pet(ctx, kOwner).hp() == before.hp,
              "a terminal lethal hit has no surviving foe to drain");
    } else check_result(ctx, before, true);
}

void test_bridge() {
    Source killed(fixture(true), 1234u);
    cast(killed, true);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother, false);
    cast(direct, false);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "real late drain and recovery reached an identical direct decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], kDrain, "833 clone materialized the actual delayed drain heal in ws");
    parked.matches(replay, "actual post-drain HP, PP, and timing state survive cloning");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Probe switched_before(other, 1);
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    check_result(other, switched_before, false);
    parked.matches(root, "a new target in another branch did not change the original recovery");
    parked.matches(replay, "a new target in another branch did not change the replay");
    const Checkpoint switched(other);
    for (bool use : {false, true, false}) {
        const int target = use ? 1 : replay.on_stage[kFoe];
        const Probe before(replay, target);
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, use ? Action::SelectSkill : Action::Skip);
        submit(*fork, kFoe, use ? Action::ChoosePet : Action::Skip, target);
        check_result(replay, before, use);
        control.matches(direct.context(), "branch inputs do not advance direct play");
        parked.matches(root, "a new genuine drain did not alter the mother");
        switched.matches(other, "the independently switched sibling stays unchanged");
        submit(direct, kOwner, use ? Action::SelectSkill : Action::Skip);
        submit(direct, kFoe, use ? Action::ChoosePet : Action::Skip, target);
        Checkpoint(direct.context()).matches(replay, "genuine damage, HP, restoration, PP, RNG, timers and bucket state agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers match");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_bridge();
}
