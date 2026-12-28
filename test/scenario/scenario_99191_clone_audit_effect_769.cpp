// Native 769: full SQLite 36321 [769:50]. Measure normal red from each
// turn's own variance draw, independently of Poison true damage. The old
// SKILL_EFFECT grant boosts that hit but is physically removed by the next
// successful attack before its red calculation; it never boosts a plain follow-up.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kLead = 0, kReserve = 1;
constexpr int kMove = 36321, kPlain = 12651, kPoisonMove = 24951, kBasic = 10037;
constexpr int kCastSlot = 0, kPlainSlot = 1, kPoisonSlot = 2;
constexpr int kEffect = 769, kPct = 50, kPower = 130, kHp = 4000;
constexpr int kPoison = static_cast<int>(AbnormalStatusId::Poison);
constexpr unsigned kSeed = 1235u;

std::array<SeerRobot, 2> fixture() {
    // Same neutral stats, no STAB, no critical hits or traits. The original
    // 12651 is also a special 130-power, 95-accuracy, must-hit skill with no clauses.
    const auto owner = scenario::make_pet(1, "769 caster", {kMove, kPlain, kPoisonMove, kBasic, kBasic}, 220, 100, kHp);
    const auto foe = scenario::make_pet(2, "original target", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kHp);
    const auto reserve = scenario::make_pet(3, "healthy reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void carriers(const BattleContext& ctx) {
    const auto& caster = pet(ctx, kOwner);
    const auto& move = caster.skills[kCastSlot];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == kPower && move.accuracy == 95 && move.must_hit &&
          move.priority == 1 && move.pp == 10 && move.maxPP == 10 && move.carryEffects.empty() &&
          move.effectBranches().size() == 1 && hit.size() == 1 && hit[0].registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the full genuine 36321 retains its 130 power, 95 accuracy, must-hit, +1 priority and sole effect timing");
    const auto& e = hit[0].effect;
    CHECK((e.id == kEffect && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kPct}), "the unaltered native SQLite slice is 769:50");
    const auto& plain = caster.skills[kPlainSlot];
    CHECK(plain.id == kPlain && plain.type == SkillType::Special && plain.power == kPower && plain.accuracy == 95 && plain.must_hit &&
          plain.priority == 0 && plain.effectBranches().empty() && plain.carryEffects.empty(), "use complete original 12651 as the equally powered plain control");
    const auto& poison = caster.skills[kPoisonSlot];
    check_native(poison, 11, {100});
    CHECK(poison.id == kPoisonMove && poison.type == SkillType::Attribute && poison.must_hit && poison.accuracy == 100,
          "24951 is the complete real Ancient Poison carrier");
}

void grants(const BattleContext& ctx, bool positive_hit) {
    CHECK(ctx.attack_boost_grants[kFoe].empty(), "no opposing attack grant was introduced");
    const auto& entries = ctx.attack_boost_grants[kOwner];
    if (!positive_hit) {
        CHECK(entries.empty(), "a successful ordinary attack consumes the old entry before damage; a poisoned target cannot put a new one back");
        return;
    }
    // Legacy order: Skills::execute consumes older entries before SKILL_EFFECT.
    // The new count-one grant amplifies this hit and remains until the next
    // successful attack (or owner switch), so it is not a second damage boost.
    CHECK(entries.size() == 1 && entries[0].source_effect_id == kEffect && entries[0].remaining == 1 && entries[0].pct == kPct,
          "the real post-hit decision retains exactly the original {769,1,50} marker, not a permanent damage modifier");
}

using Landed = std::array<int, 4>;
Landed landed(const BattleContext& ctx, int side, int slot) {
    const auto& hit = ctx.last_landed_hit[side][slot];
    return {hit.actor, hit.amount, hit.kind, int(hit.valid)};
}

struct AuditCheckpoint {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::uint64_t draws;
    std::array<std::array<Landed, 6>, 2> hits{};
    std::array<std::vector<std::array<int, 3>>, 2> pending;
    std::array<int, 2> raw{};

    explicit AuditCheckpoint(const BattleContext& ctx)
        : base(ctx), timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {
        for (int side : {kOwner, kFoe}) {
            for (int i = 0; i < 6; ++i) hits[side][i] = landed(ctx, side, i);
            for (const auto& g : ctx.attack_boost_grants[side]) pending[side].push_back({g.source_effect_id, g.remaining, g.pct});
            raw[side] = ctx.ws.raw_attack_damage[side];
        }
    }

    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers, label << ": raw status slots differ");
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
        for (int side : {kOwner, kFoe}) {
            for (int i = 0; i < 6; ++i) CHECK(landed(ctx, side, i) == hits[side][i], label << ": landed ledger for side=" << side << " slot=" << i);
            std::vector<std::array<int, 3>> actual;
            for (const auto& g : ctx.attack_boost_grants[side]) actual.push_back({g.source_effect_id, g.remaining, g.pct});
            CHECK(actual == pending[side] && ctx.ws.raw_attack_damage[side] == raw[side], label << ": grants or raw red differ");
        }
    }
};

void play(auto& fight, int own_slot, bool swap = false) {
    const auto& ctx = fight.context();
    const int round = ctx.roundCount;
    submit(fight, kOwner, Action::SelectSkill, own_slot);
    submit(fight, kFoe, swap ? Action::ChoosePet : Action::Skip, swap ? kReserve : 0);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the ordinary legal inputs advanced exactly one round");
}

int poison(auto& fight) {
    const auto& ctx = fight.context();
    CHECK(!ctx.has_any_active_abnormal_status(kFoe), "the real Poison fixture starts from a clear target");
    const auto& slot = pet(ctx, kOwner).skills[kPoisonSlot];
    const int pp = slot.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    play(fight, kPoisonSlot);
    CHECK(slot.id == kPoisonMove && slot.pp == pp - 1 && ctx.has_active_abnormal_status(kFoe, kPoison),
          "the original attribute move actually spent PP and applied Ancient Poison");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_ANOMALY_APPLIED && ev.actor == kOwner && ev.target == kFoe && ev.amount == kPoison;
    }), 1, "one genuine Ancient application originated in real 24951, not a test status write");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kPoison), round + 2, "the actual timer is two rounds");
    return round + 2;
}

struct Shot {
    int variance, base, red, poison_damage, target, expired;
    bool operator==(const Shot&) const = default;
};

Shot strike(auto& fight, int slot, bool boosted, bool poisoned = false, bool swap = false) {
    const auto& ctx = fight.context();
    const int target_slot = swap ? kReserve : ctx.on_stage[kFoe];
    const auto& target = ctx.seerRobot[kFoe].elfPets[target_slot];
    const auto& move = pet(ctx, kOwner).skills[slot];
    const int hp = target.hp(), pp = move.pp, owner_hp = pet(ctx, kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    if (!swap) CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kPoison), poisoned, "769 checks a genuinely active target anomaly, not the raw stale timer");
    CHECK(move.id == (slot == kCastSlot ? kMove : kPlain) && move.must_hit && !ctx.has_any_active_abnormal_status(kOwner),
          "both complete attacks really retain the same variance-only hit conditions");
    SbsRng witness(ctx.rng());
    const int variance = 217 + witness.next() % 39; // Value copy, no gameplay draw or reseed.
    // Neutral fixture: 100 SpA / 100 SpD, no STAB, type restraint 1, crit 0.
    // The engine first floors the variance result, then integer-divides the 150% product.
    const int base = static_cast<int>((0.84 * 100.0 / 100.0 * kPower + 2) * variance / 255.0);
    const int wanted = boosted ? base * (100 + kPct) / 100 : base;
    play(fight, slot, swap);
    CHECK(ctx.on_stage[kFoe] == target_slot && move.pp == pp - 1 && pet(ctx, kOwner).hp() == owner_hp,
          "the actual attack reached the selected target and spent the original PP");
    CHECK(ctx.rng().state() == witness.state() && ctx.rng().draw_count() == witness.draw_count(),
          "this lane used exactly its own ordinary damage variance draw");
    int hits = 0, normal = 0, poison_red = 0, expired = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& ev : sample.events) {
            if (ev.type == EventType::EVENT_HIT && ev.actor == kOwner && ev.target == kFoe) ++hits;
            if (ev.type == EventType::EVENT_ANOMALY_EXPIRED && ev.target == kFoe && ev.amount == kPoison) ++expired;
            if (ev.type != EventType::EVENT_TAKE_DAMAGE || ev.target != kFoe) continue;
            if (ev.actor == kOwner && ev.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                normal += ev.amount;
                CHECK(sample.pet_slot[kFoe] == target_slot && sample.pending_damage == ev.amount && sample.resolved_damage == ev.amount,
                      "the genuine damage-state tape holds the already-scaled normal red snapshot for that slot");
            } else if (ev.actor == kFoe && ev.damage_kind == static_cast<int>(DamageKind::TRUE_DMG)) {
                poison_red += ev.amount;
            } else CHECK(false, "there is no unintended damage channel in this fixture");
        }
    }
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_SKILL_USED && ev.actor == kOwner && ev.target == kFoe && ev.skill_id == move.id;
    }), 1, "the complete original move actually executed once");
    CHECK_EQ(hits, 1, "the genuine chosen special attack actually hit");
    CHECK_EQ(normal, wanted, "769 must scale the integer base by 150/100 only for a healthy target; compare this lane's own variance");
    CHECK_EQ(ctx.ws.raw_attack_damage[kOwner], normal, "the pre-pipeline raw ledger already includes 769, not the pre-grant base");
    CHECK_EQ(poison_red, poisoned ? kHp / 8 : 0, "actual target Poison true damage is distinct from normal red");
    CHECK_EQ(hp - target.hp(), normal + poison_red, "target HP loss reconciles real red and separately typed Poison");
    grants(ctx, boosted);
    if (!poisoned) CHECK((landed(ctx, kFoe, target_slot) == Landed{kOwner, normal, static_cast<int>(DamageKind::NORMAL), 1}),
                         "the healthy recipient's last landed ledger is the exact actual normal hit");
    return {variance, base, normal, poison_red, target_slot, expired};
}

void describe(std::string_view label, const Shot& shot) {
    std::cout << "[769] " << label << ": slot=" << shot.target << " variance=" << shot.variance << " base=" << shot.base
              << " red=" << shot.red << " Poison true=" << shot.poison_damage << " expiry=" << shot.expired << std::endl;
}

void test_769() {
    const auto teams = fixture();
    Source mother(teams, kSeed), direct(teams, kSeed), same_roll_plain(teams, kSeed);
    for (auto* battle : {&mother, &direct, &same_roll_plain}) carriers(battle->context());
    const auto first = strike(mother, kCastSlot, true);
    const auto straight_first = strike(direct, kCastSlot, true);
    const auto plain = strike(same_roll_plain, kPlainSlot, false);
    CHECK(first == straight_first && first.variance == plain.variance && first.base == plain.red && first.base % 2 == 1 &&
          mother.context().rng().state() == same_roll_plain.context().rng().state(),
          "a separately verified same-start 12651 roll gives actual plain red and an odd base, without assuming later lanes align");
    describe("same-start 12651", plain);
    describe("real pre-clone 36321", first);
    const auto& root = mother.context();
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "same-seed legal decisions after actual amplified red");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    std::cout << "[769] clone admission: round=" << replay.roundCount << " exact positive hit=" << first.red
              << " and one legacy marker before the next successful attack" << std::endl;
    CHECK_EQ(replay.last_landed_hit[kFoe][kLead].amount, first.red,
             "769_CLONE_LAST_NORMAL_RED: the admitted fork retains the exact amplified normal damage that really landed");
    for (const auto* branch : {&replay, &other}) {
        CHECK(landed(*branch, kFoe, kLead) == landed(root, kFoe, kLead), "exact amount, actor, validity and NORMAL kind are materialized");
        grants(*branch, true);
        parked.matches(*branch, "both legal clones keep the real positive hit and the original grant state");
    }

    poison(*sibling);
    grants(other, true); // A real attribute action does not perform attack consumption.
    const int benched_hp = pet(other, kFoe).hp();
    const auto switched = strike(*sibling, kCastSlot, true, false, true);
    CHECK(other.on_stage[kFoe] == kReserve && other.get_abnormal_status_end_round(kFoe, kPoison) == 0 &&
          other.seerRobot[kFoe].elfPets[kLead].hp() == benched_hp,
          "genuine target switch clears Poison and the amplified attack lands on the healthy reserve, not the old lead");
    describe("sibling healthy target switch", switched);
    const auto other_plain = strike(*sibling, kPlainSlot, false);
    describe("sibling ordinary follow-up", other_plain);
    const AuditCheckpoint alternate(other);

    // In a separate fork, send the plain follow-up at a healthy replacement.
    // This legally consumes the marker without overwriting the first target's red ledger.
    auto settling = mother.clone();
    strike(*settling, kPlainSlot, false, false, true);
    const auto& cleared = settling->context();
    CHECK(landed(cleared, kFoe, kLead) == landed(root, kFoe, kLead),
          "a plain hit against a different slot leaves the actual old lead's amplified hit in its ledger");
    const AuditCheckpoint zero_pending(cleared);
    std::string error;
    auto settled = settling->clone(error);
    CHECK(settled, "the legal settled sibling also clones with no pending attack boost: " << error);
    grants(settled->context(), false);
    zero_pending.matches(settled->context(), "the old lead's exact hit also survives admission after normal grant cleanup");
    std::cout << "[769] additional admission: no pending grant after plain hit, old target still records " << first.red << std::endl;
    parked.matches(root, "switching the sibling does not advance the original");
    parked.matches(replay, "switching the sibling does not advance replay");
    parked.matches(direct.context(), "switching the sibling does not advance straight play");

    const auto pair_shot = [&](int slot, bool boost, bool active, std::string_view label) {
        const AuditCheckpoint before(replay);
        const auto straight = strike(direct, slot, boost, active);
        before.matches(replay, "straight continuation cannot advance the replay before its own draw");
        const auto copied = strike(*fork, slot, boost, active);
        CHECK(straight == copied, "only the paired same-seed same-input continuations agree on exact variance and damage");
        AuditCheckpoint(direct.context()).matches(replay, "paired exact HP, PP, stages, raw timers, boosts, ledgers, RNG and tape");
        parked.matches(root, "paired continuation did not advance the original");
        alternate.matches(other, "paired continuation did not alter the independently switched sibling");
        zero_pending.matches(settling->context(), "paired continuation did not alter the zero-pending sibling");
        zero_pending.matches(settled->context(), "paired continuation did not alter the zero-pending descendant");
        describe(label, copied);
        return copied;
    };
    pair_shot(kPlainSlot, false, false, "ordinary follow-up; zero pending");
    const int end = poison(direct), replay_end = poison(*fork);
    CHECK_EQ(replay_end, end, "independently applying actual 24951 reached the same raw Poison timer");
    AuditCheckpoint(direct.context()).matches(replay, "real installed Poison agrees before probing the gate");
    pair_shot(kCastSlot, false, true, "Poison active; no boost");
    CHECK(replay.roundCount == end && !replay.has_active_abnormal_status(kFoe, kPoison), "real Poison is inactive at its exclusive end");
    const auto expired = pair_shot(kCastSlot, true, false, "Poison expired; boost re-enabled");
    CHECK(expired.expired == 1 && replay.get_abnormal_status_end_round(kFoe, kPoison) == 0,
          "genuine round cleanup records natural expiry and clears the raw slot");
    pair_shot(kPlainSlot, false, false, "ordinary follow-up after re-enabled boost");
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_769();
}
