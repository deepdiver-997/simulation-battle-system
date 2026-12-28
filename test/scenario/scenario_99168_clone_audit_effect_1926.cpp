// Native 1926 on full SQLite 29198 [1283,1065,1926,843]: two attack
// penetrations against the same real 36562 [1208:1] reversal seal. Park
// after the first actual penetration; neither pierce consumes the seal.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kCarrier = 29198, kReversal = 36562, kGrowl = 20002, kBasic = 10037, kAgility = 20017;
constexpr int kPen = 1926, kSeal = 1208, kAtk = 0, kSpeed = 4;
constexpr int kCastSlot = 0, kGrowlSlot = 1, kAttackSlot = 2, kAgilitySlot = 3;
constexpr unsigned kSeed = 1234u;

enum class Armor { Pierced, Blocked, Unsealed };

std::array<SeerRobot, 2> fixture() {
    // All moves are original SQLite moves with zero base critical rate.
    const auto owner = scenario::make_pet(1, "piercer", {kCarrier, kGrowl, kBasic, kAgility, kBasic}, 200, 100, 4000);
    const auto reserve = scenario::make_pet(2, "reserve", {kBasic, kBasic, kBasic, kAgility, kBasic}, 180, 100, 4000);
    const auto foe = scenario::make_pet(3, "seal holder", {kReversal, kBasic, kBasic, kBasic, kBasic}, 100, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct AuditCheckpoint {
    Checkpoint base; // HP, PP, stages, displayed rule tickets, timed buckets, RNG state and tape.
    decltype(BattleContext::abnormal_status_end_round) raw_timers;
    std::uint64_t draws;

    explicit AuditCheckpoint(const BattleContext& ctx)
        : base(ctx), raw_timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {}

    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(raw_timers == ctx.abnormal_status_end_round, label << ": raw timers differ");
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
    }
};

const RuleTicket* ticket(const BattleContext& ctx, int effect) {
    const RuleTicket* found = nullptr;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != effect) continue;
        CHECK(!found && !ctx.rule_center_.is_expired(t, ctx.roundCount), "expected at most one live native ticket for " << effect);
        found = &t;
    }
    return found;
}

int check_pen(const BattleContext& ctx, int charges) {
    const auto* p = ticket(ctx, kPen);
    CHECK_EQ(ctx.rule_center_.count_penetrate(kOwner, RuleCategory::PENETRATE_ATTACK), charges > 0 ? 1 : 0,
             "1926 is the sole native attack penetration ticket, removed at zero");
    CHECK_EQ(ctx.rule_center_.count_penetrate(kOwner, RuleCategory::PENETRATE_ATTRIBUTE), 0,
             "1926 does not grant the attribute penetration path");
    if (charges == 0) {
        CHECK(!p, "no 1926 grant remains");
        return 0;
    }
    CHECK(p && p->category == RuleCategory::PENETRATE_ATTACK && p->source_owner == kOwner && p->target == kOwner &&
          p->scope == EffectScope::ON_STAGE && p->remaining_counts == charges && p->remaining_rounds == 0 &&
          p->pen_ignore_attack_immunity && !p->pen_ignore_damage_limit && p->pen_level == 1 && p->source_id > 0,
          "1926 is a counted native ON_STAGE attack-immunity credential, not an inherent flag or a round window");
    return p->source_id;
}

int check_seal(const BattleContext& ctx, bool live) {
    const auto* s = ticket(ctx, kSeal);
    if (!live) {
        CHECK(!s, "no 1208 seal remains");
        return 0;
    }
    CHECK(s && s->category == RuleCategory::SEAL && s->subtype == static_cast<int>(SealKind::SEAL_ATTACK) &&
          s->source_owner == kFoe && s->target == kOwner && s->scope == EffectScope::ON_STAGE &&
          s->remaining_counts == 1 && s->remaining_rounds == 0 && s->penetrable && !s->consumed_when_pierced &&
          !s->condition && s->source_id > 0, "1208 is the original penetrable, non-consuming, one-use ATTACK seal");
    return s->source_id;
}

void check_carriers(const BattleContext& ctx) {
    const auto& owner = pet(ctx, kOwner);
    const auto& cast = owner.skills[kCastSlot];
    const auto& def = pet(ctx, kFoe).skills[0];
    CHECK(cast.id == kCarrier && cast.type == SkillType::Attribute && cast.power == 0 && cast.accuracy == 95 &&
          cast.must_hit && cast.priority == 0 && cast.pp == 5 && cast.maxPP == 5 && cast.carryEffects.empty(),
          "29198 is the untouched SQLite carrier with its actual hit rules and PP");
    const auto& hit = cast.effectBranches().at(SkillExecResult::HIT);
    CHECK(cast.effectBranches().size() == 1 && hit.size() == 4, "all four original clauses remain on 29198");
    const auto check = [&](int pos, int id, std::initializer_list<int> args) {
        const auto& e = hit[pos].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) &&
              !e.args.extra && e.args.owned_int_args.size() == args.size() + 2 &&
              std::equal(args.begin(), args.end(), e.args.owned_int_args.begin() + 2),
              "original native SQLite clause and payload for " << id);
    };
    check(0, 1283, {1});
    check(1, 1065, {4, 3, 2});
    check(2, kPen, {2});
    check(3, 843, {2, 2});
    check_native(owner.skills[kGrowlSlot], 5, {0, 100, -1});
    check_native(owner.skills[kAgilitySlot], 4, {kSpeed, 100, 2});
    check_native(def, kSeal, {1});
    CHECK(def.id == kReversal && def.type == SkillType::Physical && def.power == 140 && def.accuracy == 95 &&
          !def.must_hit && def.priority == 0 && def.pp == 5 && def.maxPP == 5 && def.carryEffects.empty(),
          "36562 is the untouched original 95%-accuracy attack");
    const auto& basic = owner.skills[kAttackSlot];
    CHECK(basic.id == kBasic && basic.type == SkillType::Physical && basic.power == 60 && basic.must_hit &&
          basic.effectBranches().empty() && !basic.penetration_flags.ignore_attack_immunity &&
          !basic.penetration_flags.ignore_damage_limit && !basic.penetration_flags.force_execute,
          "10037 has no inherent penetration or other effect to explain the armor event");
}

void check_windows(const BattleContext& ctx) {
    const auto has_live_node = [&](State timing, int id, int duration) {
        const auto& nodes = ctx.skills_effects.at(timing, kOwner);
        return std::any_of(nodes.begin(), nodes.end(), [&](const auto& entry) {
            const auto& n = entry.second;
            return n.getEffectId() == id && n.source_id_ == id && n.getDurationRounds() == duration &&
                   !n.isExpired(ctx.roundCount) && EffectFactory::is_clone_audited(*n.getEffect());
        });
    };
    CHECK(has_live_node(State::BATTLE_FIRST_AFTER_ACTION, 1065, 4) &&
          has_live_node(State::BATTLE_SECOND_AFTER_ACTION, 1065, 4) &&
          has_live_node(State::BATTLE_FIRST_MOVE_RIGHT, 843, 2),
          "the original timed heal/pink and priority companions are live with their full durations");
}

struct AttackEvidence {
    int red = 0, pink = 0, hits = 0, armor = 0, blocked = 0;
};

AttackEvidence attack(auto& fight, Armor expected, int seal_id, bool counter = false) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[kAttackSlot];
    const int pp = move.pp, hp = pet(ctx, kFoe).hp(), owner_hp = pet(ctx, kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, Action::SelectSkill, kAttackSlot);
    submit(fight, kFoe, counter ? Action::SelectSkill : Action::Skip, counter ? 1 : 0);
    fresh_decision(ctx);
    CHECK(move.id == kBasic && move.pp == pp - 1, "every real attack attempt paid the original PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.target == kFoe && e.skill_id == kBasic;
    }), 1, "the intended attack entered the real skill execution path");

    AttackEvidence out;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kFoe && e.target == kOwner) {
                CHECK(e.amount == kSeal && e.grant_id == seal_id && seal_id > 0, "armor came from the original specific 1208 grant");
                ++out.armor;
                out.blocked += e.blocked;
            }
            if (e.actor != kOwner || e.target != kFoe) continue;
            if (e.type == EventType::EVENT_HIT) ++out.hits;
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) out.red += e.amount;
            else if (e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE)) out.pink += e.amount;
            else CHECK(false, "the intact fixture should not produce any other owner damage channel");
        }
    }
    CHECK_EQ(out.armor, expected == Armor::Unsealed ? 0 : 1, "the original armor resolves exactly once only while present");
    CHECK_EQ(out.blocked, expected == Armor::Blocked ? 1 : 0,
             "1926_ARMOR_OUTCOME: the live 1208 must report pierced until the native charge runs out");
    CHECK_EQ(out.hits, expected == Armor::Blocked ? 0 : 1, "a pierced or unsealed attack really hits; a blocked attack never does");
    CHECK(expected == Armor::Blocked ? out.red == 0 : out.red > 0, "red-damage tape confirms the attack outcome, independent of 1065 pink");
    CHECK_EQ(hp - pet(ctx, kFoe).hp(), out.red + out.pink, "target HP reconciles both real damage channels");
    if (counter) {
        CHECK_EQ(ctx.ws.preemptive_level[kOwner], 2, "the retained native 843 gives actual +2 priority with both attacks selected");
        CHECK(pet(ctx, kOwner).hp() < owner_hp, "the genuine counter hit supplies missing HP for the next 1065 tick");
    }
    return out;
}

struct Grants { int pen = 0, seal = 0; };

Grants setup(Source& fight, bool drop) {
    const auto& ctx = fight.context();
    check_carriers(ctx);
    submit(fight, kOwner, drop ? Action::SelectSkill : Action::Skip, drop ? kGrowlSlot : 0);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_level(kFoe, kAtk), drop ? -1 : 0, "the target has a real Growl drop only in the positive fixture");
    if (drop) CHECK_EQ(pet(ctx, kOwner).skills[kGrowlSlot].pp, 39, "20002 was really used");
    check_seal(ctx, false);
    check_pen(ctx, 0);

    const auto from = ctx.tape_.samples().size();
    const int owner_hp = pet(ctx, kOwner).hp();
    submit(fight, kOwner, Action::SelectSkill, kCastSlot);
    submit(fight, kFoe, Action::SelectSkill, 0);
    fresh_decision(ctx);
    CHECK(pet(ctx, kOwner).skills[kCastSlot].pp == 4 && pet(ctx, kFoe).skills[0].pp == 4 && pet(ctx, kOwner).hp() < owner_hp,
          "both full carrier moves ran and the actual 36562 did real red damage without editing accuracy");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_HIT && e.actor == kFoe && e.target == kOwner;
    }), 1, "36562 really hit in both reversal and no-drop control cases");
    CHECK_EQ(ctx.ability_level(kFoe, kAtk), drop ? 1 : 0, "36562 reverses the genuine -1 to +1, or leaves a neutral stage alone");
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(ctx.ability_level(kOwner, i), 2, "native 1283 doubled the all-stage boost because 29198 moved first");
    }
    check_windows(ctx);
    const Grants ids{check_pen(ctx, 2), check_seal(ctx, drop)};
    CHECK(ids.pen != ids.seal, "penetration and armor have distinct grant handles");
    return ids;
}

void test_native_penetration() {
    const auto teams = fixture();
    Source mother(teams, kSeed), direct(teams, kSeed), no_drop(teams, kSeed);
    setup(no_drop, false);
    const auto ids = setup(mother, true), straight_ids = setup(direct, true);
    CHECK(ids.pen == straight_ids.pen && ids.seal == straight_ids.seal, "same-seed prefix minted the same two handles");
    AuditCheckpoint(mother.context()).matches(direct.context(), "matching straight play before the first penetration");
    const auto first = attack(mother, Armor::Pierced, ids.seal);
    const auto straight_first = attack(direct, Armor::Pierced, ids.seal);
    CHECK(first.red == straight_first.red && first.pink > 0 && first.pink == straight_first.pink,
          "both real first penetrations hit and the retained 1065 supplies equal positive pink damage");
    const auto& root = mother.context();
    CHECK(check_pen(root, 1) == ids.pen && check_seal(root, true) == ids.seal,
          "real first penetration spends exactly one 1926 charge without consuming or replacing the 1208 seal");
    check_windows(root);
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "same-seed play after the real first penetration");
    std::cout << "[1926] pre-clone first pierce: round=" << root.roundCount << " pen=2->1 seal=1 red=" << first.red
              << " pink=" << first.pink << std::endl;

    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    for (const auto* branch : {&replay, &other}) {
        CHECK(check_pen(*branch, 1) == ids.pen && check_seal(*branch, true) == ids.seal,
              "admitted branch preserved the partially spent 1926 ticket and original 1208 grant");
        check_windows(*branch);
        parked.matches(*branch, "clone preserved the legal post-penetration decision, native tickets and original tape");
    }
    std::cout << "[1926] clone admission: pen grant=" << ids.pen << " seal grant=" << ids.seal << " counts=1/1" << std::endl;

    const int speed = other.ability_level(kOwner, kSpeed);
    const int agility_pp = pet(other, kOwner).skills[kAgilitySlot].pp;
    const auto attr_from = other.tape_.samples().size();
    submit(*sibling, kOwner, Action::SelectSkill, kAgilitySlot);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.ability_level(kOwner, kSpeed) == speed + 2 && pet(other, kOwner).skills[kAgilitySlot].pp == agility_pp - 1,
          "real Agility executed and raised the original pet's speed");
    CHECK_EQ(count_events(other, attr_from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED;
    }), 0, "an actual attribute skill does not even resolve the attack seal");
    CHECK(check_pen(other, 1) == ids.pen && check_seal(other, true) == ids.seal,
          "the real attribute skill spends neither counted attack ticket");
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the sibling put the owner's reserve on stage");
    check_pen(other, 0);
    CHECK_EQ(check_seal(other, true), ids.seal, "owner switch removes its ON_STAGE pierce but preserves the foe's seal");
    const auto reserve = attack(*sibling, Armor::Blocked, ids.seal);
    check_seal(other, false);
    std::cout << "[1926] sibling: attribute left counts 1/1; switch left 0/1; reserve blocked red=" << reserve.red << std::endl;
    parked.matches(root, "sibling did not change the source tickets or any checkpoint state");
    parked.matches(replay, "sibling did not change the replay tickets or any checkpoint state");
    parked.matches(direct.context(), "sibling did not advance independent straight play");
    const AuditCheckpoint switched(other);

    int ordinal = 2;
    for (Armor phase : {Armor::Pierced, Armor::Blocked, Armor::Unsealed}) {
        const AuditCheckpoint before(replay);
        // The authentic reply in phase 2 supplies missing HP for the 1065
        // window. Pink and red are intentionally accounted separately.
        const int handle = phase == Armor::Unsealed ? 0 : ids.seal;
        const auto straight = attack(direct, phase, handle, phase == Armor::Pierced);
        before.matches(replay, "straight play cannot advance the replay before its attack");
        const auto branched = attack(*fork, phase, handle, phase == Armor::Pierced);
        CHECK(branched.red == straight.red && branched.pink == straight.pink && branched.blocked == straight.blocked,
              "independent continuation agreed on armor and separately typed damage");
        if (phase == Armor::Blocked) {
            CHECK(branched.pink > 0 && branched.red == 0 && branched.hits == 0,
                  "retained 1065 still deals pink even though actual 1208 stopped the attack and all red");
        }
        check_pen(replay, 0);
        CHECK_EQ(check_seal(replay, phase == Armor::Pierced), phase == Armor::Pierced ? ids.seal : 0,
                 "second penetration keeps the original grant; the third attack consumes it and the fourth sees none");
        AuditCheckpoint(direct.context()).matches(replay, "independent continuation agrees after each real attack attempt");
        parked.matches(root, "replay did not alter the mother");
        switched.matches(other, "replay did not alter the switched sibling");
        std::cout << "[1926] attempt=" << ordinal++ << " armor=" << branched.armor << " blocked=" << branched.blocked
                  << " pen=0 red=" << branched.red << " pink=" << branched.pink << std::endl;
    }
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_native_penetration();
}
