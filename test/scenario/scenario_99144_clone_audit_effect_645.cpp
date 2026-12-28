// Effect 645: full 16330 [645:3,3] triples the genuine power view only
// below one third HP. The actual printed +2 priority and power stay intact.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 16330, kHeal = 20309, kBasic = 10037;
constexpr int kMax = 1200, kBoundary = kMax / 3, kBase = 60, kRaised = kBase * 3;

std::array<SeerRobot, 2> fixture(int hp) {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kHeal, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() = hp;
    const auto reserve = scenario::make_pet(2, "audit fixture", {kMove, kHeal, kBasic, kBasic, kBasic}, 180, 100, kMax);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 600, 4500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

int attack(auto& duel, int power) {
    const auto& ctx = duel.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const int before = pet(ctx, kFoe).hp(), pp = move.pp;
    submit(duel, kOwner, Action::SelectSkill);
    submit(duel, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && move.power == kBase && ctx.ws.preemptive_level[kOwner] == 2,
          "the intact real carrier keeps printed power, inherent priority and PP cost");
    CHECK_EQ(ctx.ws.skill_power_view[kOwner].value, power, "real 645 multiplies the resolved power view only below one-third HP");
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(red > 0 && pet(ctx, kFoe).hp() == before - red && ctx.resolvedDamage.final == red,
          "the actual attack's true landed red damage accounts for the resulting HP loss");
    return red;
}

int prepare(Source& source, int hp, int power) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 645, {3, 3});
    check_native(pet(ctx, kOwner).skills[1], 43, {3});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.accuracy == 100 && !move.must_hit &&
              pet(ctx, kOwner).hp() == hp && pet(ctx, kOwner).numericalBase[NumericalPropertyIndex::HP] == kMax,
          "the actual complete DB carrier uses the original relative HP boundary and natural hit rules");
    return attack(source, power);
}

void test_threshold() {
    Source equal(fixture(kBoundary), 1234u);
    const int base_red = prepare(equal, kBoundary, kBase);
    Source mother(fixture(kBoundary - 1), 1234u);
    Source direct(fixture(kBoundary - 1), 1234u);
    const int raised_red = prepare(mother, kBoundary - 1, kRaised);
    const int same_red = prepare(direct, kBoundary - 1, kRaised);
    CHECK(raised_red > base_red && raised_red == same_red, "a one-HP difference crosses the exact original power threshold and genuinely changes red damage");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both played duels reached the same actual below-threshold attack decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.skill_power_view[kOwner].value, kRaised, "645 clone materialized the actual tripled low-HP power view");
    CHECK_EQ(replay.ws.raw_attack_damage[kOwner], raised_red, "the exact resulting red ledger persisted as well");
    parked.matches(replay, "the clone retains actual HP, PP, power and red damage at the decision");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && pet(other, kOwner).hp() == kMax, "only the alternate branch chose its healthy reserve");
    attack(*sibling, kBase);
    parked.matches(root, "the other caster's normal result did not change the parked original power view");
    parked.matches(replay, "the alternate action did not advance this replay");
    const Checkpoint switched(other);
    const auto matched = [&](auto play) {
        const Checkpoint control(direct.context());
        play(*fork);
        control.matches(direct.context(), "the replay cannot advance independent direct play");
        parked.matches(root, "no new HP threshold transition changes the parked original");
        switched.matches(other, "the healthy reserve's outcome stayed independently parked");
        play(direct);
        Checkpoint(direct.context()).matches(replay, "true HP, PP, stages, time buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    matched([](auto& duel) {
        submit(duel, kOwner, Action::SelectSkill, 1);
        submit(duel, kFoe, Action::Skip);
        const auto& ctx = duel.context();
        fresh_decision(ctx);
        CHECK(pet(ctx, kOwner).hp() == kBoundary - 1 + kMax / 3 && ctx.ws.last_heal_amount[kOwner] == kMax / 3,
              "the genuine recovery changes actual HP across the threshold");
    });
    matched([](auto& duel) { attack(duel, kBase); });
    for (int i = 0; i < 3 && pet(replay, kOwner).hp() >= kBoundary; ++i) {
        matched([](auto& duel) {
            const int hp = pet(duel.context(), kOwner).hp();
            submit(duel, kOwner, Action::Skip);
            submit(duel, kFoe, Action::SelectSkill);
            fresh_decision(duel.context());
            const int after = pet(duel.context(), kOwner).hp();
            CHECK(after > 0 && after < hp, "an authentic opposing hit restores the low-HP condition without knocking out the user");
        });
    }
    CHECK(pet(replay, kOwner).hp() < kBoundary, "real opposing damage crossed below the threshold again");
    matched([](auto& duel) { attack(duel, kRaised); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_threshold();
}
