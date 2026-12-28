// Effect 5: SQLite moves 20002 and 10005 / effect_info[5]; stat_drop and the
// native legacy gate in resources/moves_lib/stat_dispel.cpp are the audit basis.
// Fork after a real stat drop, then prove the level, RNG, and switch reset belong to each battle.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kCaster = 0;
constexpr int kFoe = 1;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kAccuracy = 5;
constexpr int kGrowl = 20002;
constexpr int kBubble = 10005;
constexpr int kTackle = 10001;

std::array<SeerRobot, 2> fixture(int move) {
    std::array<BattlePetMessage, 6> caster{}, foe{};
    for (auto* party : {&caster, &foe}) {
        for (auto& message : *party) message.pet_id = -1;
    }
    caster[0] = {.pet_id = 6, .chosen_skills_id = {move, 10004, 10018, 10024, 10027}, .trust_bar = false};
    foe[0] = {.pet_id = 12, .chosen_skills_id = {10037, kTackle, 10008, 10009, 10033}, .trust_bar = false};
    foe[1] = {.pet_id = 120, .chosen_skills_id = {kTackle, 10088, 10297, 10354, 10355}, .trust_bar = false};
    return {SeerRobotFactory::create_robot(caster), SeerRobotFactory::create_robot(foe)};
}

void cast(auto& battle) {
    submit(battle, kCaster, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(battle.context());
}

// 官方 2026-12-25 包把攻击技基础暴击 0→1/16，暴击掷骰会多消耗一个 RNG，
// 把本场景定标好的 seed 序列（命中/15% 门/伤害浮动）整体位移。
// 本场景审的是 effect 5 的减益语义，暴击是纯噪声：全场钉 0，恢复旧消耗序列。
void pin_no_crit(BattleContext& ctx) {
    for (auto& robot : ctx.seerRobot)
        for (auto& pet : robot.elfPets)
            scenario::set_crit_sixteenths(pet, 0);
}

void check_drop(const BattleContext& ctx, std::size_t begin, int stat, int expected, int move) {
    CHECK_EQ(count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kCaster && e.skill_id == move;
    }), 1, "the DB carrier was actually used");
    CHECK_EQ(count_events(ctx, begin, [=](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe &&
               e.stat_index == stat && e.level_delta == -1;
    }), expected, "only the target gets the stat event");
    CHECK_EQ(ctx.ability_levels[kFoe][stat], -expected, "target's real level");
    CHECK_EQ(ctx.ws.view_levels[kFoe][stat], -expected, "target's level view follows the real level");
    CHECK_EQ(ctx.ability_levels[kCaster][stat], 0, "the caster's own level is unaffected");
}

void test_after_growl() {
    Source mother(fixture(kGrowl), 1234u);
    auto& ctx = mother.context();
    pin_no_crit(ctx);
    check_native(ctx.getPet(kCaster).skills[0], 5, {kAttack, 100, -1});
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    const auto begin = ctx.tape_.samples().size();
    auto expected_rng = ctx.rng();
    expected_rng.next();  // Accuracy only: the native 100% clause short-circuits.
    cast(mother);
    check_drop(ctx, begin, kAttack, 1, kGrowl);
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 1, "Growl spent a use");
    CHECK_EQ(ctx.rng().state(), expected_rng.state(), "100% did not draw for effect 5");

    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    CHECK_EQ(fork->context().ability_levels[kFoe][kAttack], -1, "the existing drop survives clone materialization");
    parked.matches(fork->context(), "new fork at the post-Growl decision");

    auto sibling = mother.clone();
    submit(*sibling, kCaster, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    CHECK(sibling->context().on_stage[kFoe] == 1 && sibling->context().ability_levels[kFoe][kAttack] == 0,
          "a real switch clears the old pet's weakness in that branch only");
    parked.matches(ctx, "mother after divergent sibling switch");
    parked.matches(fork->context(), "control fork after divergent sibling switch");

    const auto both = [&](int side, Action action, int index = 0) {
        const Checkpoint before(ctx);
        submit(*fork, side, action, index);
        before.matches(ctx, "mother before its matching input");
        submit(mother, side, action, index);
        Checkpoint(ctx).matches(fork->context(), "fork vs direct mother advance");
    };
    both(kCaster, Action::SelectSkill);
    both(kFoe, Action::SelectSkill, 1);
    CHECK_EQ(ctx.ability_levels[kFoe][kAttack], -2, "a second use accumulates the copied level");
    both(kCaster, Action::Skip);
    both(kFoe, Action::ChoosePet, 1);
    CHECK(ctx.on_stage[kFoe] == 1 && ctx.ability_levels[kFoe][kAttack] == 0,
          "the matching real switch clears levels in both battles");
    fresh_decision(ctx);
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 2, "only the two casts spent PP");
}

void test_bubble(unsigned int seed, int ticket, int applied) {
    Source mother(fixture(kBubble), seed);
    auto& ctx = mother.context();
    pin_no_crit(ctx);
    check_native(ctx.getPet(kCaster).skills[0], 5, {kAccuracy, 15, -1});
    const auto before = ctx.tape_.samples().size();
    const int pp = ctx.getPet(kCaster).skills[0].pp;
    auto expected_rng = ctx.rng();
    expected_rng.next();  // Move accuracy.
    CHECK_EQ(expected_rng.next() % 100, ticket, "seed exercises the exact native gate boundary");
    expected_rng.next();  // Damage variance.
    const Checkpoint parked(ctx);
    auto fork = mother.clone();
    cast(*fork);
    parked.matches(ctx, "Bubble in the fork did not draw from the mother");
    cast(mother);
    Checkpoint(ctx).matches(fork->context(), "natural 15% gate in source and fork");
    check_drop(ctx, before, kAccuracy, applied, kBubble);
    CHECK_EQ(ctx.rng().state(), expected_rng.state(), "Bubble uses exactly three draws");
    CHECK_EQ(ctx.getPet(kCaster).skills[0].pp, pp - 1, "Bubble spent a use");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_after_growl();
    test_bubble(140u, 14, 1);
    test_bubble(56u, 15, 0);
}
