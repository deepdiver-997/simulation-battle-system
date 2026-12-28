// Clone audit for 1444, the only effect on real move 36855. On HIT the engine
// adds floor(panel power * missing HP / max HP) to the power view; even a
// truncated +0 at positive missing HP requests the second red damage roll.
// Live attacks and heals cover that boundary and scaling. Clone at an ordinary
// input window after the scaled hit; replay a partial heal, hit and natural miss
// against an independent same-seed FSM while a sibling instead heals to full.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 36855, kChip = 10037, kHeavy = 10140, kHalfHeal = 20027, kFullHeal = 20607;
constexpr int kHp = 1000, kBase = 140, kLowHp = 449, kScaledPower = 217, kScaledRed = 166;
constexpr unsigned kSeed = 19;

ElfPet make_pet(int id, const std::array<int, 5>& ids, int speed, int physical, int special, int hp) {
    numerical_properties stats{};
    stats[NumericalPropertyIndex::PHYSICAL_ATTACK] = physical;
    stats[NumericalPropertyIndex::SPECIAL_ATTACK] = special;
    stats[NumericalPropertyIndex::DEFENSE] = 100;
    stats[NumericalPropertyIndex::SPECIAL_DEFENSE] = 100;
    stats[NumericalPropertyIndex::SPEED] = speed;
    stats[NumericalPropertyIndex::HP] = hp;
    std::array<Skills, 5> skills{Skills(ids[0]), Skills(ids[1]), Skills(ids[2]),
                                 Skills(ids[3]), Skills(ids[4])};
    // 官方 2026-12-25 包把攻击技基础暴击 0→1/16；暴击掷骰多消耗一个 RNG，会位移
    // 本文件 strike() 定标的 draws 模型。沿审计家族惯例把 ctx 宠物暴击统一钉 0，
    // DB 真值由 Skills(kMove) 直构在 check_carrier 里另行核对。
    for (Skills& s : skills) s.critical_strike_rate = 0.0f;
    return ElfPet(id, "audit fixture", {0, 0}, Gender::NONE, {}, {}, stats, hp, 0, false,
                  std::move(skills));
}

std::array<SeerRobot, 2> fixture() {
    const auto owner = make_pet(1, {kMove, kHalfHeal, kFullHeal, kChip, kChip}, 200, 100, 100, kHp);
    const auto foe = make_pet(2, {kChip, kHeavy, kChip, kChip, kChip}, 100, 10, 500, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

std::size_t play(auto& game, int owner_slot, int foe_slot) {
    const auto& ctx = game.context();
    const auto& own_skill = pet(ctx, kOwner).skills[owner_slot];
    const auto& foe_skill = pet(ctx, kFoe).skills[foe_slot < 0 ? 0 : foe_slot];
    const int owner_pp = own_skill.pp, foe_pp = foe_skill.pp;
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    submit(game, kOwner, Action::SelectSkill, owner_slot);
    submit(game, kFoe, foe_slot < 0 ? Action::Skip : Action::SelectSkill, foe_slot < 0 ? 0 : foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "real choices advanced exactly one round");
    CHECK_EQ(own_skill.pp, owner_pp - 1, "the selected owner skill spent real PP");
    CHECK_EQ(foe_skill.pp, foe_pp - (foe_slot >= 0), "the foe spent PP only for a skill choice");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& event) {
        return event.type == EventType::EVENT_SKILL_USED && event.actor == kOwner && event.skill_id == own_skill.id;
    }), 1, "one real use of the selected DB move");
    return begin;
}

void red_event(const BattleContext& ctx, std::size_t begin, int target, int expected) {
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& event) {
        if (event.type != EventType::EVENT_TAKE_DAMAGE || event.target != target) return false;
        CHECK(event.actor == 1 - target && event.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                  event.amount == expected, "only the expected red damage landed");
        return true;
    }), expected > 0 ? 1 : 0, "exact number of landed red damage events");
}

void strike(auto& game, int foe_slot, int hp_at_hit, int incoming, int power, int red, int draws) {
    const auto& ctx = game.context();
    CHECK_EQ(pet(ctx, kOwner).hp(), hp_at_hit, "the carrier starts the round at the expected actual HP");
    const int foe_hp = pet(ctx, kFoe).hp();
    auto expected_rng = ctx.rng();
    for (int i = 0; i < draws; ++i) expected_rng.next();
    const auto begin = play(game, 0, foe_slot);
    const bool hit = red > 0;
    CHECK(ctx.ws.skill_exec_result[kOwner] == (hit ? SkillExecResult::HIT : SkillExecResult::SKILL_INVALID),
          "the unmodified 95%-accuracy carrier uses the real hit/miss gate");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& event) {
        return event.type == EventType::EVENT_SKILL_INVALID && event.actor == kOwner;
    }), hit ? 0 : 1, "the natural miss takes the invalid path once");
    CHECK_EQ(ctx.ws.skill_power_view[kOwner].value, power, "1444 uses the exact HP-scaled power on hit, never on miss");
    CHECK(!ctx.ws.skill_power_view[kOwner].rewritten, "the damage path consumed the per-execution rewrite flag");
    CHECK_EQ(ctx.rng().state(), expected_rng.state(), "1444 redraws at any positive HP loss on hit, even at truncated +0");
    CHECK_EQ(ctx.ws.raw_attack_damage[kOwner], red, "1444 uses the final damage roll, not the discarded first roll");
    CHECK_EQ(foe_hp - pet(ctx, kFoe).hp(), red, "the 1444 hit or miss produced the exact opposing HP delta");
    CHECK_EQ(hp_at_hit - pet(ctx, kOwner).hp(), incoming, "real incoming damage changes the next 1444 HP input");
    red_event(ctx, begin, kFoe, red);
    red_event(ctx, begin, kOwner, incoming);
}

void heal(auto& game, int slot, int amount) {
    const auto& ctx = game.context();
    const int hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp();
    const auto begin = play(game, slot, -1);
    CHECK_EQ(pet(ctx, kOwner).hp() - hp, amount, "the real heal changed the exact HP input to the next 1444 use");
    CHECK_EQ(pet(ctx, kFoe).hp(), foe_hp, "the heal did not damage the foe");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& event) {
        return event.type == EventType::EVENT_HEAL_RESTORED && event.target == kOwner && event.amount == amount;
    }), 1, "one actual heal restored the asserted HP");
}

void prepare(Source& game) {
    const auto& ctx = game.context();
    const auto& owner = pet(ctx, kOwner);
    const auto& carrier = owner.skills[0];
    check_native(carrier, 1444, {});
    check_native(owner.skills[1], 43, {2});
    check_native(owner.skills[2], 43, {1});
    CHECK(carrier.id == kMove && carrier.type == SkillType::Special && carrier.power == kBase &&
              carrier.accuracy == 95 && carrier.priority == 0 && carrier.pp == 5 && carrier.maxPP == 5 &&
              !carrier.must_hit && carrier.critical_strike_rate == 0 &&
              Skills(kMove).critical_strike_rate == 6.25f,
          "retain the complete 36855 DB carrier (harness pins ctx crit to 0; the 12-25 DB base crit is 1/16)");
    // The faster owner attacks before each incoming hit. The first 6 HP lost
    // leave floor(140*6/1000)=0; the second hit makes the next power 140+77.
    strike(game, 0, kHp, 6, kBase, 109, 3);
    strike(game, 1, 994, 545, kBase, 107, 4);
    strike(game, -1, kLowHp, 0, kScaledPower, kScaledRed, 3);
}

void test_power_scaling() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent setup reproduced the scaled landed hit");

    // MUT ws: skip only materialization of BattleCloneFieldOrdinal::ws at this clone.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.skill_power_view[kOwner].value, kScaledPower, "1444 clone retained the actual 217-power view after the low-HP hit");
    CHECK_EQ(replay.ws.raw_attack_damage[kOwner], kScaledRed, "1444 clone retained the actual recalculated 166-red ledger");
    parked.matches(replay, "the copied decision retained HP, PP, power, RNG and tape");

    auto sibling = mother.clone();
    const auto& alternate = sibling->context();
    heal(*sibling, 2, kHp - kLowHp);
    strike(*sibling, -1, kHp, 0, kBase, 118, 2);
    parked.matches(root, "full healing and attacking on the sibling did not change the mother");
    parked.matches(replay, "full healing and attacking on the sibling did not change replay");
    parked.matches(direct.context(), "the sibling did not advance the independent direct game");
    const Checkpoint diverged(alternate);

    const auto matched = [&](auto play_next) {
        const Checkpoint control(direct.context());
        play_next(*fork);
        control.matches(direct.context(), "replay did not advance the independent live game");
        parked.matches(root, "replay did not change the parked low-HP source or its scaled hit");
        diverged.matches(alternate, "replay did not change the fully healed sibling or its base-power hit");
        play_next(direct);
        Checkpoint(direct.context()).matches(replay, "live direct and replay FSMs agree after this round");
    };
    matched([](auto& game) { heal(game, 1, 500); });
    matched([](auto& game) { strike(game, -1, 949, 0, 147, 123, 3); });
    matched([](auto& game) { strike(game, -1, 949, 0, kBase, 0, 1); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_power_scaling();
}
