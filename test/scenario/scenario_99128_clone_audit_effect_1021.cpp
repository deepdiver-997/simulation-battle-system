// Effect 1021: full 35107 [1021:50] adds 50% red damage against an
// unboosted opponent. Real 20103 boosts only Accuracy, which the current
// six-slot predicate counts despite the older five-stat comment.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 35107, kBuff = 20103, kBasic = 10037;
constexpr int kAccuracy = 5, kHp = 3500, kAmp = 50;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBuff, kBasic, kBasic, kBasic, kBasic}, 100, 100, kHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBuff, kBasic, kBasic, kBasic, kBasic}, 100, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void stages(const BattleContext& ctx, int accuracy) {
    CHECK_EQ(ctx.ability_levels[kFoe][kAccuracy], accuracy, "1021 uses the opponent's actual Accuracy stage in its boost gate");
    for (int slot = 0; slot < BattleContext::kAbilityLevelSlotCount; ++slot) {
        CHECK_EQ(ctx.ability_levels[kOwner][slot], 0, "the attacker has no stages");
        if (slot != kAccuracy) CHECK_EQ(ctx.ability_levels[kFoe][slot], 0, "the opponent has no other stages");
    }
}

void attack(auto& game, Action foe_action, int target_slot, int end_accuracy, int amp, int red) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& buff = pet(ctx, kFoe).skills[0];
    const int move_pp = move.pp, buff_pp = buff.pp;
    const int target_hp = ctx.seerRobot[kFoe].elfPets[target_slot].hp();
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    submit(game, kOwner, Action::SelectSkill);
    submit(game, kFoe, foe_action, foe_action == Action::ChoosePet ? target_slot : 0);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real inputs advanced one round");
    CHECK_EQ(ctx.on_stage[kFoe], target_slot, "the intended opposing pet actually received the hit");
    CHECK_EQ(move.pp, move_pp - 1, "the full carrier spent one PP");
    if (foe_action == Action::SelectSkill) {
        CHECK_EQ(buff.pp, buff_pp - 1, "the real opposing buff spent one PP");
        CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& event) {
            return event.type == EventType::EVENT_SKILL_USED && event.actor == kFoe && event.skill_id == kBuff;
        }), 1, "the opponent actually used 20103");
    } else if (foe_action == Action::ChoosePet) {
        CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& event) {
            return event.type == EventType::EVENT_ENTER_STAGE && event.actor == kFoe;
        }), 1, "the unboosted target actually entered through the FSM");
    }
    stages(ctx, end_accuracy);
    CHECK_EQ(ctx.ws.damage_add_pct[kOwner], amp, "1021 writes exactly +50 only if the current target has no positive stages");
    CHECK_EQ(target_hp - pet(ctx, kFoe).hp(), red, "1021 landed the exact expected red HP loss");
    const int base_red = ctx.ws.raw_attack_damage[kOwner];
    CHECK_EQ(base_red + base_red * amp / 100, red, "the additive pipeline applies 1021 to the pre-amp red ledger");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& event) {
        if (event.type != EventType::EVENT_TAKE_DAMAGE || event.target != kFoe) return false;
        CHECK(event.actor == kOwner && event.damage_kind == static_cast<int>(DamageKind::NORMAL) && event.amount == red,
              "the original carrier emitted only the exact landed red damage");
        return true;
    }), 1, "one actual red damage event for the single hit");
}

void prepare(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& buff = pet(ctx, kFoe).skills[0];
    check_native(move, 1021, {kAmp});
    check_native(buff, 4, {kAccuracy, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 130 && move.accuracy == 95 &&
              move.priority == 0 && move.pp == 10 && !move.must_hit && move.critical_strike_rate == 0,
          "retain the full 35107 DB carrier, including its hit and crit rules");
    CHECK(buff.id == kBuff && buff.type == SkillType::Attribute && buff.must_hit, "use the unmodified opposing Accuracy buff");
    stages(ctx, 0);
    // The faster owner lands the amplified hit before the foe raises Accuracy.
    attack(game, Action::SelectSkill, 0, 2, kAmp, 142);
}

void test_amp() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent setup reproduced the amplified hit and actual Accuracy boost");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.damage_add_pct[kOwner], kAmp, "1021 clone materialized the actual +50 additive damage amp");
    CHECK_EQ(replay.ws.raw_attack_damage[kOwner], 95, "1021 clone retained the exact pre-amp ledger for the 142-red hit");
    stages(replay, 2);
    parked.matches(replay, "the fork preserved both the last amplified hit and the new gating stage");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    attack(*sibling, Action::ChoosePet, 1, 0, kAmp, 163);
    CHECK_EQ(other.seerRobot[kFoe].elfPets[0].hp(), pet(root, kFoe).hp(), "the switched branch did not damage its benched target");
    parked.matches(root, "switching only the sibling did not change the parked boosted target");
    parked.matches(replay, "the sibling switch did not change replay's target or stages");
    parked.matches(direct.context(), "the sibling switch did not advance the independent direct game");
    const Checkpoint switched(other);

    const auto matched = [&](Action foe_action, int accuracy, int red) {
        const Checkpoint control(direct.context());
        attack(*fork, foe_action, 0, accuracy, 0, red);
        control.matches(direct.context(), "replay did not advance the independently played control");
        parked.matches(root, "replay did not alter the parked amplified hit or boosted target");
        switched.matches(other, "replay did not alter the sibling's switched target or amplified hit");
        attack(direct, foe_action, 0, accuracy, 0, red);
        Checkpoint(direct.context()).matches(replay, "actual round, HP, PP, stages, buckets, RNG and tape match direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    };
    matched(Action::Skip, 2, 109);
    CHECK_EQ(other.ws.raw_attack_damage[kOwner], replay.ws.raw_attack_damage[kOwner],
             "the same-roll switched target took 163 instead of 109 solely because 1021 was restored");
    matched(Action::SelectSkill, 4, 108);
    matched(Action::Skip, 4, 111);
    CHECK(root.ws.damage_add_pct[kOwner] == kAmp && other.ws.damage_add_pct[kOwner] == kAmp,
          "later unamplified replay did not reset either parked branch's actual +50 workspace amp");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_amp();
}
