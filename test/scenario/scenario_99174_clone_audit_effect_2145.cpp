// Native 2145 on full SQLite 37556 [2145:2]. Real 24951 puts Ancient
// Poison on the caster; 37556 cures it and reapplies Poison via Modern.
// Preserve the existing asymmetric routing: the attribute seal limits the foe;
// the MOVE_RIGHT attack ticket is defender-side, so it filters the caster's
// attack effects against that foe, not the foe's return attack or red damage.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kEffect = 2145, kMove = 37556, kPoisonMove = 24951, kAgility = 20017;
constexpr int kAttack = 19781, kBasic = 10037, kDuration = 2, kSpeed = 4, kHp = 4000;
constexpr int kMoveSlot = 0, kAttackSlot = 1, kAttrSlot = 2, kBasicSlot = 3;
constexpr int kPoison = static_cast<int>(AbnormalStatusId::Poison);
constexpr unsigned kSeed = 1234u;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot, 2> fixture() {
    // Equal defense and neutral types; every original fixture move has zero base crit.
    const auto owner = scenario::make_pet(1, "transfer caster", {kMove, kAttack, kAgility, kBasic, kBasic}, 70, 100, kHp);
    const auto reserve = scenario::make_pet(2, "replacement", {kBasic, kAttack, kAgility, kBasic, kBasic}, 80, 100, kHp);
    const auto foe = scenario::make_pet(3, "poison user", {kPoisonMove, kAttack, kAgility, kBasic, kBasic}, 200, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct AuditCheckpoint {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::uint64_t draws;

    explicit AuditCheckpoint(const BattleContext& ctx)
        : base(ctx), timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {}

    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers, label << ": raw anomaly timers differ");
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
    }
};

const Effect& cast_effect(const BattleContext& ctx) {
    return pet(ctx, kOwner).skills[kMoveSlot].effectBranches().at(SkillExecResult::HIT).front().effect;
}

void check_carriers(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[kMoveSlot];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 120 && move.accuracy == 95 &&
          !move.must_hit && move.priority == 0 && move.pp == 10 && move.maxPP == 10 && move.carryEffects.empty() &&
          move.effectBranches().size() == 1 && hit.size() == 1 && hit[0].registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "use full untouched 37556 including its genuine 95% roll and original SKILL_EFFECT registration");
    const auto& e = hit[0].effect;
    CHECK((e.id == kEffect && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kDuration} && e.args.owned_vec_offsets.empty() &&
           e.args.owned_vec_sizes.empty()), "the ordinary cast keeps its original untagged native SQLite payload");
    const auto& poison = pet(ctx, kFoe).skills[0];
    CHECK(poison.id == kPoisonMove && poison.type == SkillType::Attribute && poison.must_hit && poison.accuracy == 100,
          "the full real Ancient Poison move is unchanged");
    check_native(poison, 11, {100});
    check_native(pet(ctx, kFoe).skills[kAttrSlot], 4, {kSpeed, 100, 2});
    for (int side : {kOwner, kFoe}) {
        const auto& attack = pet(ctx, side).skills[kAttackSlot];
        check_native(attack, 93, {100, 250});
        CHECK(attack.id == kAttack && attack.must_hit && attack.power == 140 && !attack.penetration_flags.force_execute,
              "use genuine 19781, an ordinary red hit with a separately observable fixed-pink clause");
    }
}

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, n] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (n.getEffectId() != kEffect || n.isExpired(ctx.roundCount) ||
            n.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!found, "one live native 2145 runtime tick at most");
        found = &n;
    }
    return found;
}

void check_tick(const BattleContext& ctx, int start) {
    const auto* n = live_tick(ctx);
    CHECK(n, "the genuine 2145 arms a live MOVE_RIGHT attack tick");
    const auto& e = *n->getEffect();
    CHECK(n->getTriggerState() == kTiming && n->owner() == kOwner && n->source_id_ == kEffect &&
          n->getRegisteredRound() == start && n->getDurationRounds() == kDuration && e.left_round == kDuration &&
          n->scope_ == EffectScope::ON_STAGE && n->valid_id_ == ctx.round_effect_valid_id[kOwner] &&
          n->isRoundEffect() && !n->once_, "preserve the helper's delayed start, lifetime, source, owner, scope and epoch");
    CHECK((e.logic == cast_effect(ctx).logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kDuration} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{3} && e.args.vec_count == 1 && e.args.int_count == 3 &&
           e.args.int_args == e.args.owned_int_args.data() && e.args.vec_offsets == e.args.owned_vec_offsets.data() &&
           e.args.vec_sizes == e.args.owned_vec_sizes.data()), "the owned three-int tick and shape tag retain the audited cast identity");
}

int seal_handle(const BattleContext& ctx) {
    int id = 0;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != kEffect || t.category != RuleCategory::SEAL) continue;
        // SEAL uses a decrementing counter; notify() does not use the absolute-window is_expired query.
        CHECK(id == 0 && t.source_id > 0 && t.subtype == static_cast<int>(SealKind::SEAL_ATTRIBUTE_HIT) &&
              t.source_owner == kOwner && t.target == kFoe && t.scope == EffectScope::ON_STAGE &&
              t.penetrable && !t.consumed_when_pierced && t.remaining_counts == 0 && t.remaining_rounds == 1 &&
              !t.condition && !t.pool_mod && !t.anomaly_roll && !t.anomaly_condition,
              "2145 has its data-only decrementing attribute hit-invalid seal: "
              << nlohmann::json::parse(ctx.getFullStateJson()).at("ruleTickets").dump());
        id = t.source_id;
    }
    return id;
}

int attack_tickets(const BattleContext& ctx) {
    int count = 0;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != kEffect || t.category != RuleCategory::HIT_INVALID_ATTACK) continue;
        CHECK(t.target == kFoe && t.subtype == static_cast<int>(HitInvalidMode::kEffectsOnly) && t.remaining_counts == 1,
              "the old attack ticket is effects-only and stored on the defender it protects");
        ++count;
    }
    return count;
}

struct Window { int start, poison_end, seal; };

Window prepare(Source& fight, bool use_poison) {
    const auto& ctx = fight.context();
    check_carriers(ctx);
    const int poison_round = ctx.roundCount;
    const auto poison_from = ctx.tape_.samples().size();
    submit(fight, kOwner, Action::Skip);
    submit(fight, kFoe, use_poison ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, use_poison ? 4 : 5, "the real Poison carrier pays PP only when selected");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kOwner, kPoison), use_poison ? poison_round + 2 : 0,
             "only the real Ancient carrier owns a nondefault raw caster timer");
    CHECK_EQ(count_events(ctx, poison_from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kFoe && e.target == kOwner && e.amount == kPoison;
    }), int(use_poison), "24951 actually applies Ancient Poison in the real positive setup");
    CHECK(!ctx.has_any_active_abnormal_status(kFoe), "the future recipient starts clean");

    const int cast_round = ctx.roundCount;
    const int old_hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, Action::SelectSkill, kMoveSlot);
    submit(fight, kFoe, Action::SelectSkill, kBasicSlot);
    fresh_decision(ctx);
    CHECK(pet(ctx, kOwner).skills[kMoveSlot].pp == 9 && pet(ctx, kFoe).skills[kBasicSlot].pp == 19,
          "the real 95%-accuracy carrier and the foil consumed their actual PP");
    std::vector<std::pair<int, int>> uses;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_USED) uses.emplace_back(e.actor, e.skill_id);
        }
    }
    CHECK((uses == std::vector<std::pair<int, int>>{{kFoe, kBasic}, {kOwner, kMove}}),
          "real tape shows 37556 used as the second mover, after the recipient acted");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_HIT && e.actor == kOwner && e.target == kFoe;
    }), 1, "37556 landed naturally without bypassing the original hit rule");
    CHECK(ctx.ws.raw_attack_damage[kOwner] > 0 && old_hp - pet(ctx, kFoe).hp() == ctx.ws.raw_attack_damage[kOwner],
          "the carrier did real red damage, and the post-action recipient has not taken a Poison action tick yet");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kOwner, kPoison), 0, "the caster's source Poison timer was actually cleared");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kPoison;
    }), int(use_poison), "a new recipient Poison application occurs only from real source Poison");
    CHECK_EQ(attack_tickets(ctx), 0, "registration does not run the future MOVE_RIGHT attack grant early");
    if (!use_poison) {
        CHECK(!live_tick(ctx) && seal_handle(ctx) == 0 && ctx.get_abnormal_status_end_round(kFoe, kPoison) == 0,
              "a real hit with no source anomaly creates no timer, seal or attack runtime node");
        return {0, 0, 0};
    }
    const Window window{cast_round + 1, cast_round + 2, seal_handle(ctx)};
    CHECK(window.seal > 0 && ctx.roundCount == window.start && ctx.has_active_abnormal_status(kFoe, kPoison) &&
          ctx.get_abnormal_status_end_round(kFoe, kPoison) == window.poison_end,
          "clone at a fresh decision with the actual newly applied Modern Poison timer and a live native attribute seal");
    check_tick(ctx, window.start);
    std::cout << "[2145] cast round=" << cast_round << " red=" << ctx.ws.raw_attack_damage[kOwner]
              << " caster poison=0 foe poison end=" << window.poison_end << " tick start=" << window.start
              << " seal=" << window.seal << std::endl;
    return window;
}

struct Phase { bool attr, filter_owner_attack, filter_attr, poisoned; };
constexpr std::array phases{Phase{true, true, true, true}, Phase{false, true, false, false}, Phase{true, false, false, false}};
struct Probe { std::array<int, 2> red{}, pink{}; int armor = 0, speed_delta = 0; };

Probe probe(auto& fight, Phase phase, int seal, bool switch_owner = false) {
    const auto& ctx = fight.context();
    const int foe_slot = phase.attr ? kAttrSlot : kAttackSlot;
    const auto& owner = ctx.seerRobot[kOwner].elfPets[switch_owner ? 1 : 0];
    const auto& foe = pet(ctx, kFoe);
    const std::array hp{owner.hp(), foe.hp()};
    const int our_pp = owner.skills[kAttackSlot].pp, their_pp = foe.skills[foe_slot].pp;
    const int speed = ctx.ability_level(kFoe, kSpeed);
    const auto from = ctx.tape_.samples().size();
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kPoison), phase.poisoned, "recipient Poison has the original exclusive end");
    submit(fight, kOwner, switch_owner ? Action::ChoosePet : Action::SelectSkill, switch_owner ? 1 : kAttackSlot);
    submit(fight, kFoe, Action::SelectSkill, foe_slot);
    fresh_decision(ctx);
    CHECK(owner.skills[kAttackSlot].pp == our_pp - int(!switch_owner) && foe.skills[foe_slot].pp == their_pp - 1,
          "the real attack or attribute probes spent PP even when their hit effects were filtered");
    Probe out;
    std::array<int, 2> hits{}, invalid{};
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED) {
                CHECK(e.actor == kOwner && e.target == kFoe && e.amount == kEffect && e.grant_id == seal && e.blocked,
                      "the actual original 2145 attribute seal was the armor response");
                ++out.armor;
            }
            if (e.actor < 0 || e.actor > 1 || e.target != 1 - e.actor) continue;
            if (e.type == EventType::EVENT_HIT) ++hits[e.actor];
            if (e.type == EventType::EVENT_SKILL_INVALID) ++invalid[e.actor];
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) out.red[e.actor] += e.amount;
            if (e.damage_kind == static_cast<int>(DamageKind::FIXED)) out.pink[e.actor] += e.amount;
        }
    }
    CHECK((!invalid[kOwner] && !invalid[kFoe] && hits[kOwner] == int(!switch_owner) && hits[kFoe] == 1),
          "effects-only filtering does not make either real skill invalid or lose its hit");
    CHECK((switch_owner ? out.red[kOwner] == 0 : out.red[kOwner] > 0) &&
          (phase.attr ? out.red[kFoe] == 0 : out.red[kFoe] > 0), "a real attack still deals red damage inside the window");
    CHECK_EQ(out.pink[kOwner], (phase.filter_owner_attack || switch_owner) ? 0 : 250,
             "2145_ATTACK_RUNTIME_EFFECTS_ONLY: only the real caster attack's 93 pink is filtered by the timed defender-side grant");
    CHECK_EQ(out.pink[kFoe], phase.attr ? 0 : 250, "the foe's real return attack is not filtered by the defender-side ticket");
    CHECK_EQ(ctx.ws.hit_invalid_detected[kOwner], phase.filter_owner_attack, "the clone's attack uses the original runtime path");
    if (phase.filter_owner_attack) {
        CHECK_EQ(ctx.ws.hit_invalid_mode[kOwner], static_cast<int>(HitInvalidMode::kEffectsOnly),
                 "the real attack path is kEffectsOnly, not full null or skill failure");
    }
    CHECK_EQ(out.armor, int(phase.filter_attr), "only a live attribute seal resolves on the actual opposing attribute skill");
    out.speed_delta = ctx.ability_level(kFoe, kSpeed) - speed;
    CHECK_EQ(out.speed_delta, (phase.attr && !phase.filter_attr) ? 2 : 0,
             "the genuine Agility hits without its +2 only inside the actual attribute seal");
    CHECK_EQ(hp[kOwner] - owner.hp(), out.red[kFoe] + out.pink[kFoe], "owner HP reconciles genuine red and fixed pink");
    CHECK_EQ(hp[kFoe] - foe.hp(), out.red[kOwner] + out.pink[kOwner] + (phase.poisoned ? kHp / 8 : 0),
             "recipient HP also accounts for the transferred Poison's real action tick only while live");
    CHECK_EQ(attack_tickets(ctx), 0, "each successful caster attack consumes its one count; no other attack ticket is fabricated");
    return out;
}

void describe(int round, const Probe& p) {
    std::cout << "[2145] probe round=" << round << " armor=" << p.armor << " speed delta=" << p.speed_delta
              << " red=" << p.red[0] << '/' << p.red[1] << " pink=" << p.pink[0] << '/' << p.pink[1] << std::endl;
}

void test_2145() {
    const auto teams = fixture();
    Source no_source(teams, kSeed), mother(teams, kSeed), direct(teams, kSeed);
    prepare(no_source, false);
    const int no_source_round = no_source.context().roundCount;
    const auto unsuppressed = probe(no_source, {true, false, false, false}, 0);
    std::cout << "[2145] no-source control: no Poison, seal, or attack tick" << std::endl;
    describe(no_source_round, unsuppressed);
    const Window window = prepare(mother, true), control = prepare(direct, true);
    CHECK(window.start == control.start && window.poison_end == control.poison_end && window.seal == control.seal,
          "independent same-seed setup created the same ordinary timer and grant");
    const auto& root = mother.context();
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "independently reached the real post-transfer decision");
    const auto& shown = parked.base.state.at("ruleTickets");
    CHECK(std::any_of(shown.begin(), shown.end(), [&](const auto& t) {
        return t.at("sourceEffectId") == kEffect && t.at("grantId") == window.seal && t.at("rounds") == 1;
    }), "fullstate exposes the actual live 2145 attribute seal");

    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    for (const auto* branch : {&replay, &other}) {
        CHECK(branch->has_active_abnormal_status(kFoe, kPoison) &&
              branch->get_abnormal_status_end_round(kFoe, kPoison) == window.poison_end && seal_handle(*branch) == window.seal,
              "both admitted branches own the real transferred Poison and original attribute seal");
        check_tick(*branch, window.start);
        parked.matches(*branch, "admitted clone preserved timers and both runtime/attribute mechanisms with the complete tape");
    }
    std::cout << "[2145] clone admission: round=" << replay.roundCount << " poison end=" << window.poison_end
              << " seal=" << window.seal << " and tagged MOVE_RIGHT tick" << std::endl;
    const auto switched_probe = probe(*sibling, {true, false, false, true}, 0, true);
    CHECK(other.on_stage[kOwner] == 1 && !live_tick(other) && seal_handle(other) == 0 && switched_probe.speed_delta == 2,
          "actual caster switch removes its ON_STAGE attack tick and attribute seal without moving or curing the foe");
    std::cout << "[2145] sibling switch: Agility +2, no caster tick or seal; recipient still took the live Poison tick" << std::endl;
    parked.matches(root, "the switch did not move or cure the mother");
    parked.matches(replay, "the switch did not touch the replay");
    parked.matches(direct.context(), "the switch did not touch independent straight play");
    const AuditCheckpoint switched(other);

    const auto from = replay.tape_.samples().size();
    for (const Phase phase : phases) {
        const int round = replay.roundCount;
        const AuditCheckpoint before(replay);
        const int seal = phase.filter_attr ? window.seal : 0;
        const auto straight = probe(direct, phase, seal);
        before.matches(replay, "straight continuation cannot advance the copied branch before its probe");
        const auto replayed = probe(*fork, phase, seal);
        CHECK(straight.red == replayed.red && straight.pink == replayed.pink && straight.armor == replayed.armor &&
              straight.speed_delta == replayed.speed_delta, "the genuine probe outcomes agree");
        if (replay.roundCount < window.start + kDuration) check_tick(replay, window.start);
        else CHECK(!live_tick(replay), "the original attack window expired without refreshing");
        CHECK(seal_handle(replay) == 0, "the separate attribute seal expired after its remaining round");
        AuditCheckpoint(direct.context()).matches(replay, "same-seed HP, PP, stages, raw timers, rules, buckets, RNG and tape");
        parked.matches(root, "replay did not advance or cure the original");
        switched.matches(other, "replay did not advance the switched sibling");
        describe(round, replayed);
    }
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe, kPoison), 0, "the actual expired Poison raw slot was cleaned up");
    CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_EXPIRED && e.target == kFoe && e.amount == kPoison;
    }), 1, "the real continuation reports one natural Poison expiry");
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_2145();
}
