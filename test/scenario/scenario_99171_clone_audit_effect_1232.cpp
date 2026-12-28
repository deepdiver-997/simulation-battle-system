// Native 1232 on full DB move 31880: turn the caster's real -1 Attack
// and -1 Accuracy into +1/+1, then mirror exactly the pre-reversal drops
// through stat_drop. The existing Speed boost is not one of those drops.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 31880, kGrowl = 20002, kAccuracyDrop = 15596, kAgility = 20017, kMist = 20012, kBasic = 10037;
constexpr int kAttack = 0, kSpeed = 4, kAccuracy = 5;
constexpr int kMirrorSlot = 0, kAgilitySlot = 1, kAttackSlot = 2;
constexpr int kGrowlSlot = 0, kAccuracyDropSlot = 1, kMistSlot = 3;
constexpr State kRegisteredTiming = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr unsigned kSeed = 1234u;
using Levels = std::array<int, BattleContext::kAbilityLevelSlotCount>;
constexpr Levels kNeutral{}, kBoosted{0, 0, 0, 0, 2, 0}, kWeakened{-1, 0, 0, 0, 2, -1},
                 kReversed{1, 0, 0, 0, 2, 1}, kMirrored{-1, 0, 0, 0, 0, -1};

std::array<SeerRobot, 2> fixture() {
    // Neutral types, no traits or soul marks. All these exact DB moves have zero base crit.
    const auto owner = scenario::make_pet(1, "reversal caster", {kMove, kAgility, kBasic, kBasic, kBasic}, 200, 100, 4000);
    const auto foe = scenario::make_pet(2, "mirror target", {kGrowl, kAccuracyDrop, kBasic, kMist, kBasic}, 100, 100, 4000);
    const auto reserve = scenario::make_pet(3, "fresh target", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct AuditCheckpoint {
    Checkpoint base; // HP, PP, stages, buckets, RNG state and tape.
    decltype(BattleContext::abnormal_status_end_round) raw_timers;
    std::uint64_t draws;

    explicit AuditCheckpoint(const BattleContext& ctx)
        : base(ctx), raw_timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {}

    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(raw_timers == ctx.abnormal_status_end_round, label << ": raw timer slots differ");
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
    }
};

void check_levels(const BattleContext& ctx, const Levels& owner, const Levels& foe, const char* label) {
    for (int side : {kOwner, kFoe}) {
        const auto& expected = side == kOwner ? owner : foe;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            CHECK_EQ(ctx.ability_level(side, i), expected[i], label << " side=" << side << " slot=" << i);
            CHECK_EQ(ctx.ws.view_levels[side][i], expected[i], label << " view side=" << side << " slot=" << i);
        }
    }
}

void check_cast(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[kMirrorSlot];
    check_native(move, 1232, {});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 150 && move.accuracy == 95 &&
          move.must_hit && move.priority == 0 && move.pp == 5 && move.maxPP == 5 && move.carryEffects.empty(),
          "31880 keeps the complete original sole native clause and genuine accuracy/must_hit combination");
    CHECK(move.effectBranches().size() == 1 &&
          move.effectBranches().at(SkillExecResult::HIT).front().registerState == kRegisteredTiming,
          "the native clause is registered at SKILL_EFFECT with the usual FIRST-lane template");
    check_native(pet(ctx, kOwner).skills[kAgilitySlot], 4, {kSpeed, 100, 2});
    check_native(pet(ctx, kFoe).skills[kGrowlSlot], 5, {kAttack, 100, -1});
    check_native(pet(ctx, kFoe).skills[kAccuracyDropSlot], 5, {kAccuracy, 100, -1});
    check_native(pet(ctx, kFoe).skills[kMistSlot], 47, {5});
}

void setup(Source& fight, bool drops, bool immune = false) {
    const auto& ctx = fight.context();
    check_cast(ctx);
    submit(fight, kOwner, Action::SelectSkill, kAgilitySlot);
    submit(fight, kFoe, drops ? Action::SelectSkill : Action::Skip, kGrowlSlot);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[kAgilitySlot].pp, 19, "actual 20017 paid PP for the surviving Speed boost");
    if (drops) CHECK_EQ(pet(ctx, kFoe).skills[kGrowlSlot].pp, 39, "actual 20002 paid PP for its Attack drop");
    check_levels(ctx, drops ? Levels{-1, 0, 0, 0, 2, 0} : kBoosted, kNeutral, "first setup round");

    const int hp = pet(ctx, kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, Action::Skip);
    submit(fight, kFoe, drops ? Action::SelectSkill : Action::Skip, drops ? kAccuracyDropSlot : 0);
    fresh_decision(ctx);
    if (drops) {
        CHECK(pet(ctx, kFoe).skills[kAccuracyDropSlot].pp == 19 && pet(ctx, kOwner).hp() < hp,
              "actual 15596 hit and paid PP, it was not replaced with a setup write");
        CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == kAccuracy &&
                   e.level_delta == -1 && e.level_after == -1;
        }), 1, "real 15596 emitted the negative Accuracy stage change");
    }
    if (immune) {
        const auto& mist = pet(ctx, kFoe).skills[kMistSlot];
        const int pp = mist.pp;
        submit(fight, kOwner, Action::Skip);
        submit(fight, kFoe, Action::SelectSkill, kMistSlot);
        fresh_decision(ctx);
        CHECK(mist.id == kMist && mist.type == SkillType::Attribute && mist.must_hit && mist.accuracy == 100 && mist.pp == pp - 1,
              "the target used real 20012, the sole five-round stat-drop ward");
    }
    for (State timing : {State::BATTLE_FIRST_SKILL_EFFECT, State::BATTLE_SECOND_SKILL_EFFECT}) {
        CHECK_EQ(ctx.is_immune(kFoe, ImmunityType::STAT_DROP, timing), immune,
                 "only the actual Mist control has stat-drop immunity in either execution lane");
    }
    check_levels(ctx, drops ? kWeakened : kBoosted, kNeutral, "stages before the real 31880");
}

int cast_31880(auto& fight, bool reverses, bool mirrors) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[kMirrorSlot];
    const int pp = move.pp, foe_hp = pet(ctx, kFoe).hp(), owner_hp = pet(ctx, kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, Action::SelectSkill, kMirrorSlot);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.id == kMove && move.pp == pp - 1 && pet(ctx, kOwner).hp() == owner_hp, "real 31880 used PP while the opponent skipped");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.target == kFoe && e.skill_id == kMove;
    }), 1, "the selected skill really entered the FSM");
    int hits = 0, red = 0;
    auto execution_timing = State::FINISHED;
    std::vector<std::array<int, 4>> stages; // side, slot, delta, final value; preserve tape order.
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.type == EventType::EVENT_HIT && e.actor == kOwner && e.target == kFoe) {
                ++hits;
                const auto hit_timing = static_cast<State>(sample.state);
                CHECK(hit_timing == State::BATTLE_FIRST_ON_SKILL_HIT || hit_timing == State::BATTLE_SECOND_ON_SKILL_HIT,
                      "31880 emitted its hit in a real action lane");
                // The FIRST template is remapped for a second-lane cast by Skills::register_branch.
                execution_timing = hit_timing == State::BATTLE_FIRST_ON_SKILL_HIT
                    ? State::BATTLE_FIRST_SKILL_EFFECT : State::BATTLE_SECOND_SKILL_EFFECT;
            }
            if (e.type == EventType::EVENT_STAT_CHANGED) {
                CHECK(hits == 1 && red == 0 && e.state == static_cast<int>(execution_timing) && sample.state == e.state,
                      "actual changes are after hit and before red, at the caster's own SKILL_EFFECT timing");
                stages.push_back({e.target, e.stat_index, e.level_delta, e.level_after});
            }
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
                e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
        }
    }
    std::vector<std::array<int, 4>> want;
    if (reverses) want.insert(want.end(), {{kOwner, kAttack, 2, 1}, {kOwner, kAccuracy, 2, 1}});
    if (mirrors) want.insert(want.end(), {{kFoe, kAttack, -1, -1}, {kFoe, kAccuracy, -1, -1}});
    CHECK(stages == want, "1232 must emit exactly the own reversals before exactly the copied original opponent drops");
    CHECK(hits == 1 && red > 0 && red == foe_hp - pet(ctx, kFoe).hp() && red == ctx.ws.raw_attack_damage[kOwner],
          "31880 really hit, and actual red tape, raw damage and HP reconcile even when no stages change");
    if (reverses) {
        std::cout << "[1232] stage events=" << stages.size() << " at "
                  << (execution_timing == State::BATTLE_FIRST_SKILL_EFFECT ? "FIRST_SKILL_EFFECT" : "SECOND_SKILL_EFFECT")
                  << " after hit, before red" << std::endl;
    }
    return red;
}

void basic_round(auto& fight, bool switch_foe = false) {
    const auto& ctx = fight.context();
    const auto& target = ctx.seerRobot[kFoe].elfPets[switch_foe ? 1 : 0];
    const auto& caster = pet(ctx, kOwner);
    const int own_pp = caster.skills[kAttackSlot].pp, their_pp = target.skills[kAttackSlot].pp;
    const int own_hp = caster.hp(), their_hp = target.hp(), outgoing_hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, Action::SelectSkill, kAttackSlot);
    submit(fight, kFoe, switch_foe ? Action::ChoosePet : Action::SelectSkill, switch_foe ? 1 : kAttackSlot);
    fresh_decision(ctx);
    CHECK(caster.skills[kAttackSlot].id == kBasic && caster.skills[kAttackSlot].pp == own_pp - 1,
          "the ordinary original follow-up used real PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_HIT && e.actor == kOwner && e.target == kFoe;
    }), 1, "the ordinary follow-up really hit the active target");
    const int dealt = their_hp - target.hp();
    // No STAB, effectiveness 1x, 100 Def: a 60-power normal move at +1
    // Attack (150) rolls 66..77 red; the opponent at -1 Attack (66) rolls 30..35.
    CHECK(dealt == ctx.ws.raw_attack_damage[kOwner] && dealt >= 66 && dealt <= 77,
          "ordinary owner red damage uses the reversed +1 Attack stage: " << dealt);
    if (switch_foe) {
        CHECK(ctx.on_stage[kFoe] == 1 && caster.hp() == own_hp && ctx.seerRobot[kFoe].elfPets[0].hp() == outgoing_hp,
              "the real switch redirects red damage to the fresh reserve and does not attack");
        check_levels(ctx, kReversed, kNeutral, "only the switched-out foe's mirrored stages cleared");
    } else {
        const int received = own_hp - caster.hp();
        CHECK(target.skills[kAttackSlot].id == kBasic && target.skills[kAttackSlot].pp == their_pp - 1 &&
              received == ctx.ws.raw_attack_damage[kFoe] && received >= 30 && received <= 35,
              "real opposing follow-up hit with the mirrored -1 Attack stage: " << received);
        check_levels(ctx, kReversed, kMirrored, "ordinary attacks preserve both sets of stages");
    }
}

void test_1232() {
    const auto teams = fixture();
    Source no_drops(teams, kSeed), warded(teams, kSeed), mother(teams, kSeed), direct(teams, kSeed);
    setup(no_drops, false);
    const int no_drop_red = cast_31880(no_drops, false, false);
    check_levels(no_drops.context(), kBoosted, kNeutral, "without own drops the real hit changes no stages");
    setup(warded, true, true);
    const int ward_red = cast_31880(warded, true, false);
    check_levels(warded.context(), kReversed, kNeutral, "real target immunity blocks mirror, not the own reversal");
    std::cout << "[1232] controls: no drops red=" << no_drop_red << "; Mist red=" << ward_red << " own reversal only" << std::endl;

    setup(mother, true);
    setup(direct, true);
    const auto& root = mother.context();
    AuditCheckpoint(root).matches(direct.context(), "independent setup before the native 31880");
    const int prefix_red = cast_31880(mother, true, true);
    const int control_red = cast_31880(direct, true, true);
    CHECK_EQ(control_red, prefix_red, "both independently played real 31880 casts dealt identical red damage");
    check_levels(root, kReversed, kMirrored, "post-cast source with both nondefault mirror slots");
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "independent play reached the same stages, HP, PP and stage-event tape before forking");
    std::cout << "[1232] pre-clone round=" << root.roundCount << " red=" << prefix_red << '/' << control_red
              << " own Atk/Acc=+1/+1 Speed=+2; foe Atk/Acc=-1/-1" << std::endl;

    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    std::cout << "[1232] clone admission: both branches paused at round=" << replay.roundCount << std::endl;
    CHECK_EQ(replay.ability_level(kFoe, kAttack), -1,
             "1232_CLONE_MIRRORED_ATTACK: the admitted fork retains the exact mirrored Attack stage");
    check_levels(replay, kReversed, kMirrored, "admitted replay has both mirrored stages and synchronized views");
    check_levels(other, kReversed, kMirrored, "admitted sibling has both mirrored stages and synchronized views");
    parked.matches(replay, "admitted replay checkpoint");
    parked.matches(other, "admitted sibling checkpoint");

    basic_round(*sibling, true);
    std::cout << "[1232] sibling switch: foe mirror cleared on the healthy reserve; owner stages remained" << std::endl;
    parked.matches(root, "switching sibling cannot clear the mother's mirror");
    parked.matches(replay, "switching sibling cannot clear the replay's mirror");
    parked.matches(direct.context(), "switching sibling cannot clear independent straight play");
    const AuditCheckpoint switched(other);
    for (bool recast : {false, true}) {
        const AuditCheckpoint before(replay);
        if (recast) {
            const int red = cast_31880(direct, false, false);
            before.matches(replay, "straight replay cannot affect the still-parked fork");
            const int fork_red = cast_31880(*fork, false, false);
            CHECK_EQ(fork_red, red, "same-seed 31880 recast hit; no new own negative slots or duplicated mirror events");
        } else {
            basic_round(direct);
            before.matches(replay, "straight ordinary actions cannot alter the still-parked fork");
            basic_round(*fork);
        }
        check_levels(replay, kReversed, kMirrored, "both continued rounds retain the exact stage arrays");
        AuditCheckpoint(direct.context()).matches(replay, "same-seed genuine continuation plus every raw timer");
        parked.matches(root, "continuation did not advance the mother");
        switched.matches(other, "continuation did not advance the switched sibling");
        std::cout << "[1232] continuation " << (recast ? "31880 no fresh drops" : "ordinary duel") << " next round=" << replay.roundCount
                  << " owner red=" << replay.ws.raw_attack_damage[kOwner] << " foe red=" << replay.ws.raw_attack_damage[kFoe] << std::endl;
    }
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_1232();
}
