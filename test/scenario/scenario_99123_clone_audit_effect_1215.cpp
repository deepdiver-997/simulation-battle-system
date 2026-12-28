// Effect 1215: the full DB carriers 27940, 31795 and 34904 clear a genuine
// opposing shield and drop all six real stages only on successful removal.
// Shield setup uses 31280 [1012:200] after a real Swords Dance; see effect_info 1215.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Stages = std::array<int, 6>;
constexpr int kOwner = 0, kFoe = 1, kAttack = 0, kAccuracy = 5;
constexpr int kEffect = 1215, kShieldEffect = 1012, kShield = 200;
constexpr int kAttribute = 0, kSpecial = 1, kPhysical = 2, kBoost = 3, kWeak = 4;
constexpr int kFoeHp = 5000;

std::array<SeerRobot, 2> fixture(bool lower_hp) {
    const auto owner = scenario::make_pet(1, "audit fixture", {27940, 31795, 34904, 20010, 10004},
                                         200, 60, lower_hp ? 3000 : 7000);
    const auto foe = scenario::make_pet(2, "audit fixture", {31280, 10037, 10037, 10037, 10037}, 100, 100, kFoeHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {10037, 10037, 10037, 10037, 10037}, 80, 100, kFoeHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Stages foe_stages(const BattleContext& ctx) {
    Stages result{};
    std::copy_n(ctx.ability_levels[kFoe], result.size(), result.begin());
    return result;
}

void check_db(const BattleContext& ctx) {
    const auto& skills = pet(ctx, kOwner).skills;
    const std::array ids{27940, 31795, 34904};
    const std::array types{SkillType::Attribute, SkillType::Special, SkillType::Physical};
    for (int slot = kAttribute; slot <= kPhysical; ++slot) {
        const auto& move = skills[slot];
        check_native(move, kEffect, {1});
        CHECK(move.id == ids[slot] && move.type == types[slot] && move.power == (slot == kAttribute ? 0 : 140) &&
                  move.priority == 0 && move.accuracy == 95 && !move.must_hit && move.critical_strike_rate == 0.0f,
              "use the complete unchanged 1215 DB records, not synthetic clauses");
    }
    check_native(skills[kBoost], 4, {kAttack, 100, 2});
    const auto& shield_move = pet(ctx, kFoe).skills[0];
    check_native(shield_move, kShieldEffect, {kShield});
    CHECK(shield_move.id == 31280 && shield_move.type == SkillType::Physical && shield_move.power == 85 &&
              shield_move.priority == 3 && shield_move.accuracy == 100 && !shield_move.must_hit,
          "use the complete real shield-granting attack");
}

void round(auto& battle, Action own, int slot, Action foe, int foe_slot = 0) {
    const int before = battle.context().roundCount;
    submit(battle, kOwner, own, slot);
    submit(battle, kFoe, foe, foe_slot);
    fresh_decision(battle.context());
    CHECK_EQ(battle.context().roundCount, before + 1, "executed a full new round");
}

void raise_shield(auto& battle, const BattleContext& ctx, auto play) {
    CHECK_EQ(pet(ctx, kFoe).shield_bank_.total(), 0, "start with no opposing shield");
    play(battle, Action::SelectSkill, kBoost, Action::Skip);
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], 2, "Swords Dance established the real transferable boost");
    const int hp = pet(ctx, kOwner).hp();
    const int pp = pet(ctx, kFoe).skills[0].pp;
    play(battle, Action::Skip, 0, Action::SelectSkill);
    CHECK(pet(ctx, kFoe).skills[0].pp == pp - 1 && pet(ctx, kOwner).hp() < hp,
          "the opposing shield-granting move hit and spent PP");
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], 0, "31280 took the opposing boost before granting protection");
    CHECK_EQ(pet(ctx, kFoe).shield_bank_.total(), kShield, "successful real 1012 grants a true 200-point shield");
    CHECK_EQ(pet(ctx, kFoe).shield_bank_.quantity_of(kShieldEffect), kShield, "the shield is attributed to 1012");
}

struct Cast {
    int slot, pp, hp, bank;
    Stages stages;
    std::size_t tape_start;
    Cast(const BattleContext& ctx, int move_slot)
        : slot(move_slot), pp(pet(ctx, kOwner).skills[slot].pp), hp(pet(ctx, kFoe).hp()),
          bank(pet(ctx, kFoe).shield_bank_.total()), stages(foe_stages(ctx)), tape_start(ctx.tape_.samples().size()) {}
};

void check_cast(const BattleContext& ctx, const Cast& before, int drop) {
    CHECK(pet(ctx, kOwner).skills[before.slot].pp == before.pp - 1 &&
              ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT,
          "genuine 1215 carrier landed and spent PP, including the no-shield control");
    CHECK(before.slot == kAttribute ? pet(ctx, kFoe).hp() == before.hp : pet(ctx, kFoe).hp() < before.hp,
          "only the damaging 1215 carriers deal actual red damage");
    CHECK_EQ(pet(ctx, kFoe).shield_bank_.total(), 0, "the target has no residual shield after the resolved cast");
    const int breaks = count_events(ctx, before.tape_start, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SHIELD_BROKEN && e.actor == kOwner && e.target == kFoe;
    });
    const int purges = count_events(ctx, before.tape_start, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_SHIELD_BROKEN && e.actor == kOwner && e.target == kFoe && e.amount == before.bank;
    });
    CHECK_EQ(breaks, int(drop > 0), "only a shielded target emits a break");
    CHECK_EQ(purges, int(drop > 0), "the effect removes the exact live shield, not an ordinary damage break");
    CHECK((before.bank > 0) == (drop > 0), "fixture supplies a true shield exactly for the positive cases");
    for (int stat = 0; stat < static_cast<int>(before.stages.size()); ++stat) {
        CHECK_EQ(ctx.ability_levels[kFoe][stat], before.stages[stat] - drop,
                 "only successful shield removal drops each of the six real stages (slot " << stat << ')');
    }
}

void prepare(Source& source, int drop) {
    const auto& ctx = source.context();
    check_db(ctx);
    const auto play = [](auto& battle, Action own, int slot, Action foe) { round(battle, own, slot, foe); };
    raise_shield(source, ctx, play);
    round(source, Action::SelectSkill, kWeak, Action::Skip);
    const int remaining = pet(ctx, kFoe).shield_bank_.quantity_of(kShieldEffect);
    CHECK(remaining > 0 && remaining < kShield && remaining == pet(ctx, kFoe).shield_bank_.total(),
          "a genuine weak attack partially consumed the original shield");
    const Cast first(ctx, kAttribute);
    round(source, Action::SelectSkill, kAttribute, Action::Skip);
    check_cast(ctx, first, drop);
    raise_shield(source, ctx, play);
    CHECK_EQ(ctx.ability_levels[kFoe][kAccuracy], -drop, "the earned 1215 accuracy drop persists after fresh shield setup");
}

void test_shield_clear(bool lower_hp) {
    const int drop = lower_hp ? 2 : 1;
    Source mother(fixture(lower_hp), 1234u);
    Source direct(fixture(lower_hp), 1234u);
    prepare(mother, drop);
    prepare(direct, drop);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent direct play reached the same genuine shield and stage checkpoint");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kFoe][kAccuracy], -drop,
             "1215 clone materialized the nonzero real accuracy drop earned by clearing the prior shield");
    CHECK_EQ(pet(replay, kFoe).shield_bank_.quantity_of(kShieldEffect), kShield, "the new live opposing shield was also copied");
    parked.matches(replay, "clone starts at the complete parked decision");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int shielded_hp = pet(other, kFoe).hp();
    round(*sibling, Action::SelectSkill, kPhysical, Action::ChoosePet, 1);
    CHECK(other.on_stage[kFoe] == 1 && pet(other, kFoe).hp() < kFoeHp && foe_stages(other) == Stages{} &&
              other.seerRobot[kFoe].elfPets[0].hp() == shielded_hp,
          "swapping to an unshielded target makes the same physical attack land without any stage drops");
    parked.matches(root, "the alternate target did not advance or modify the mother");
    parked.matches(replay, "the alternate target did not change the replay");
    const Checkpoint switched(other);

    const auto both = [&](BattleCloneBranch& branch, Action own, int slot, Action foe) {
        const Checkpoint control(direct.context());
        round(branch, own, slot, foe);
        control.matches(direct.context(), "replay did not change the independent direct battle");
        parked.matches(root, "replay did not change the parked mother");
        switched.matches(other, "replay did not change the sibling battle");
        round(direct, own, slot, foe);
        Checkpoint(direct.context()).matches(replay, "genuine HP, PP, stages, tape, RNG and timed state agree after each replayed round");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
        CHECK_EQ(pet(replay, kFoe).shield_bank_.quantity_of(kShieldEffect),
                 pet(direct.context(), kFoe).shield_bank_.quantity_of(kShieldEffect), "source-specific shield state agrees with direct play");
    };
    const Cast shielded(replay, kPhysical);
    both(*fork, Action::SelectSkill, kPhysical, Action::Skip);
    check_cast(replay, shielded, drop);
    const Cast bare(replay, kSpecial);
    both(*fork, Action::SelectSkill, kSpecial, Action::Skip);
    check_cast(replay, bare, 0);
    raise_shield(*fork, replay, both);
    const Cast special(replay, kSpecial);
    both(*fork, Action::SelectSkill, kSpecial, Action::Skip);
    check_cast(replay, special, drop);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_shield_clear(true);
    test_shield_clear(false);
}
