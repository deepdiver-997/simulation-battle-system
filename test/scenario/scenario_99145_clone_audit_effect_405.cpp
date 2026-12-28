// Effect 405: full 14112 [405:50] adds its exact fixed segment only
// when it genuinely moves first, not against a real priority-three rival.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 14112, kBasic = 10037, kPriority = 19715, kFixed = 50;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kPriority, kBasic, kBasic, kBasic}, 100, 100, 3500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kPriority, kBasic, kBasic, kBasic}, 300, 100, 3800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Hit {
    int before_hp, red, fixed;
    bool operator==(const Hit&) const = default;
};

Hit attack(auto& duel, int foe_slot, bool first) {
    const auto& ctx = duel.context();
    const int before = pet(ctx, kFoe).hp();
    const int owner_pp = pet(ctx, kOwner).skills[0].pp, foe_pp = pet(ctx, kFoe).skills[foe_slot].pp;
    const auto from = ctx.tape_.samples().size();
    submit(duel, kOwner, Action::SelectSkill);
    submit(duel, kFoe, Action::SelectSkill, foe_slot);
    fresh_decision(ctx);
    std::vector<int> order;
    int red = 0, fixed = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_USED) order.push_back(e.actor);
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                CHECK_EQ(e.actor, kOwner, "the red hit has the actual attacker's attribution");
                red += e.amount;
            } else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::FIXED) && e.actor == -1,
                      "the original fixed_damage primitive emits the separate anonymous fixed segment");
                fixed += e.amount;
            }
        }
    }
    CHECK((order == (first ? std::vector{kOwner, kFoe} : std::vector{kFoe, kOwner})) && ctx.is_second_mover(kOwner) != first,
          "the actual skill-use order and the workspace agree on the first mover");
    CHECK(red > 0 && red == ctx.ws.raw_attack_damage[kOwner] && pet(ctx, kOwner).skills[0].pp == owner_pp - 1 &&
              pet(ctx, kFoe).skills[foe_slot].pp == foe_pp - 1, "both original DB attacks executed and paid PP");
    CHECK(fixed == (first ? kFixed : 0) && pet(ctx, kFoe).hp() == before - red - fixed,
          "only a truly first attack adds the exact fixed debit as a distinct damage segment");
    return {before, red, fixed};
}

Hit prepare(Source& duel) {
    const auto& ctx = duel.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 405, {kFixed});
    check_native(pet(ctx, kFoe).skills[1], 945, {});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 120 && move.priority == 0 &&
              move.accuracy == 100 && !move.must_hit && pet(ctx, kFoe).skills[1].id == kPriority &&
              pet(ctx, kFoe).skills[1].priority == 3, "the original complete carrier and its genuine priority rival are not modified");
    return attack(duel, 0, true);
}

void test_order() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto paid = prepare(mother);
    const auto straight = prepare(direct);
    CHECK(straight == paid && paid.fixed == kFixed, "the two independent actual opening hits included the same fixed debit");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the real first-mover damage decision is reproducible");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(paid.before_hp - paid.red - pet(replay, kFoe).hp(), paid.fixed,
             "405 clone materialized the real first-mover fixed HP debit");
    parked.matches(replay, "the branch retains the original exact red plus fixed HP loss");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kFoe], 1, "only the sibling changed to a faster genuine opposing pet");
    attack(*sibling, 0, false);
    CHECK_EQ(other.seerRobot[kFoe].elfPets[0].hp(), pet(root, kFoe).hp(), "only the independent faster target took the new red hit");
    parked.matches(root, "the alternate target did not change the original first-mover result");
    parked.matches(replay, "the alternate order did not advance replay");
    const Checkpoint switched(other);

    for (int slot : {0, 0, 1, 1}) {
        const Checkpoint control(direct.context());
        const auto result = attack(*fork, slot, slot == 0);
        control.matches(direct.context(), "the fork did not advance independent play");
        parked.matches(root, "a true change in later order did not affect the original fixed hit");
        switched.matches(other, "the alternate target and attack order remained independent");
        const auto same = attack(direct, slot, slot == 0);
        CHECK(result == same, "real seeded continuations agree on total red and additional fixed damage");
        Checkpoint(direct.context()).matches(replay, "true HP, PP, stages, time buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_order();
}
