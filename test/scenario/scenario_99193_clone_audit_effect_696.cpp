// Native 696 on real 34399 [696:10,10,30]. First arm from slot 1, which
// also carries 34399, to prove the permanent TEAM node binds the first
// matching roster slot (0), not the pet that happened to use it first.
#include "clone_audit_stored_checkpoint.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kCarrierSlot = 0, kOtherCarrierSlot = 1;
constexpr int kMove = 34399, kBasic = 10037, kMoveSlot = 0, kBasicSlot = 1;
constexpr int kEffect = 696, kStartPct = 10, kStep = 10, kCap = 30;
constexpr int kUses = 94069600 + kOwner, kArmed = 94069650 + kOwner;
constexpr State kTiming = State::BATTLE_ROUND_START;
constexpr unsigned kSeed = 1239u;

std::array<SeerRobot, 2> fixture() {
    // Both original carrier slots really know the same original 34399.
    const auto first = scenario::make_pet(1, "first carrier", {kMove, kBasic, kBasic, kBasic, kBasic}, 220, 100, 5000);
    const auto later = scenario::make_pet(2, "second carrier", {kMove, kBasic, kBasic, kBasic, kBasic}, 180, 100, 5000);
    const auto foe = scenario::make_pet(3, "crit target", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({first, later, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const Effect& cast_effect(const BattleContext& ctx, int team_slot) {
    return ctx.seerRobot[kOwner].elfPets[team_slot].skills[kMoveSlot].effectBranches().at(SkillExecResult::HIT).front().effect;
}

void check_carriers(const BattleContext& ctx) {
    // Check the DB constructors independently of the common pet helper's zero-crit default.
    CHECK(Skills(kMove).critical_strike_rate == 6.25f && Skills(kBasic).critical_strike_rate == 6.25f,
          "the 12-25 SQLite carrier and ordinary probe carry the 1/16 DB base crit (harness pets pin it to 0)");
    for (int team_slot : {kCarrierSlot, kOtherCarrierSlot}) {
        const auto& p = ctx.seerRobot[kOwner].elfPets[team_slot];
        const auto& move = p.skills[kMoveSlot];
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 130 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && move.pp == 10 && move.maxPP == 10 && move.carryEffects.empty() &&
              move.critical_strike_rate == 0 && move.effectBranches().size() == 1 && hit.size() == 1 &&
              hit.front().registerState == State::BATTLE_FIRST_SKILL_EFFECT && move.rawEffectRecords().size() == 1 &&
              move.rawEffectRecords()[0].effect_id == kEffect,
              "both slots use unchanged full 34399 with the real 95% hit gate and one native effect");
        const auto& e = hit.front().effect;
        CHECK((e.id == kEffect && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, kStartPct, kStep, kCap} &&
               e.args.owned_vec_offsets.empty() && e.args.owned_vec_sizes.empty()),
              "both genuine cast clauses keep the original untagged SQLite slice");
        const auto& basic = p.skills[kBasicSlot];
        CHECK(basic.id == kBasic && basic.must_hit && basic.type == SkillType::Physical && basic.power == 60 &&
              basic.critical_strike_rate == 0 && basic.effectBranches().empty(),
              "10037 is a full effect-free ordinary probe with the harness zero-crit default");
    }
}

struct Arm { int round, epoch; bool operator==(const Arm&) const = default; };

const ContinuousEffect* node(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, n] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (n.getEffectId() != kEffect) continue;
        CHECK(!found, "there is only one native 696 TEAM writer per side");
        found = &n;
    }
    return found;
}

void check_armed(const BattleContext& ctx, Arm arm, int uses) {
    CHECK(battle_int_slot(ctx, kUses) == uses && battle_int_slot(ctx, kArmed) == 1 &&
          ctx.plugin_storage.size() == 2 && !battle_int_slot(ctx, kUses + 1) && !battle_int_slot(ctx, kArmed + 1),
          "two exact typed side keys keep the genuine count and one-shot arming bit");
    const auto* n = node(ctx);
    CHECK(n, "the original permanent ROUND_START writer remains present");
    const auto& e = *n->getEffect();
    CHECK(n->getTriggerState() == kTiming && n->owner() == kOwner && n->source_id_ == kEffect &&
          n->getRegisteredRound() == arm.round && n->getDurationRounds() == -1 && n->scope_ == EffectScope::TEAM &&
          n->valid_id_ == arm.epoch && !n->once_ && !n->isRoundEffect() && !n->isExpired(ctx.roundCount) &&
          e.owner == kOwner && e.priority == 0 && e.left_round == -1,
          "the original permanent TEAM lifetime, source, owner and registration epoch survive switches");
    CHECK((e.logic == cast_effect(ctx, kCarrierSlot).logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kCarrierSlot, kStartPct, kStep, kCap} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5} &&
           e.args.vec_count == 1 && e.args.int_count == 5 && e.args.int_args == e.args.owned_int_args.data() &&
           e.args.vec_offsets == e.args.owned_vec_offsets.data() && e.args.vec_sizes == e.args.owned_vec_sizes.data()),
          "the five owned ints preserve the first matching roster slot and share the audited cast identity");
}

struct AuditCheckpoint {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::array<float, 2> crit_add;

    explicit AuditCheckpoint(const BattleContext& ctx)
        : base(ctx), timers(ctx.abnormal_status_end_round), crit_add{ctx.ws.crit_rate_add[kOwner], ctx.ws.crit_rate_add[kFoe]} {}
    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers, label << ": raw timer slots differ");
        CHECK(ctx.ws.crit_rate_add[kOwner] == crit_add[0] && ctx.ws.crit_rate_add[kFoe] == crit_add[1],
              label << ": exact carried crit workspace differs");
    }
};

struct Roll {
    ChancePoint point;
    int outcome, modulo;
    bool operator==(const Roll&) const = default;
};

struct NaturalSamples final : ChanceResolver {
    const BattleContext& ctx;
    mutable std::optional<SbsRng> prior;
    std::vector<Roll> accuracy, crit;
    explicit NaturalSamples(const BattleContext& c) : ctx(c) {}

    static bool is_gate(const ChancePoint& p, EngineChanceRule rule) {
        return p.kind == ChanceSiteKind::Engine && p.rule_id == static_cast<int>(rule) && p.actor == kOwner;
    }
    bool should_enumerate(const ChancePoint& p) const override {
        if (is_gate(p, EngineChanceRule::Accuracy) || is_gate(p, EngineChanceRule::CriticalHit)) prior.emplace(ctx.rng());
        return false;
    }
    int choose(const ChancePoint&) override {
        CHECK(false, "an observation-only recorder may never force a natural outcome");
        return 0;
    }
    void record_sample(const ChancePoint& p, int outcome) override {
        const bool is_crit = is_gate(p, EngineChanceRule::CriticalHit);
        if (!is_crit && !is_gate(p, EngineChanceRule::Accuracy)) return;
        const int denom = is_crit ? 10000 : 100;
        CHECK(prior && p.target == kFoe && p.subsite_id == 0 && p.round == ctx.roundCount &&
              p.draw == ChanceDraw::LegacyModulo && p.options.size() == 2 && p.options[0].id == 1 &&
              p.options[1].id == 0 && p.options[0].weight + p.options[1].weight == std::uint32_t(denom),
              "real engine accuracy and crit gates use their original denominators, not base-crit sixteenths");
        const int roll = prior->next() % denom;
        CHECK(outcome == int(roll < static_cast<int>(p.options[0].weight)) && prior->state() == ctx.rng().state() &&
              prior->draw_count() == ctx.rng().draw_count(), "one unforced natural modulo draw produced this engine result");
        (is_crit ? crit : accuracy).push_back({p, outcome, roll});
        prior.reset();
    }
};

void play(auto& fight, Action action, int index) {
    const auto& ctx = fight.context();
    const int r = ctx.roundCount;
    submit(fight, kOwner, action, index);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, r + 1, "actual legal inputs advanced one round");
}

void switch_to(auto& fight, int slot) {
    const auto& ctx = fight.context();
    const auto from = ctx.tape_.samples().size();
    play(fight, Action::ChoosePet, slot);
    CHECK(ctx.on_stage[kOwner] == slot && count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SWAP && e.actor == kOwner;
    }) == 1, "real owner choice generated exactly one genuine swap");
}

struct Shot {
    std::vector<Roll> accuracy, crit;
    int base, red, uses;
    bool operator==(const Shot&) const = default;
};

Shot attack(auto& fight, int slot, int expected_pct, int uses_after) {
    auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[slot];
    const bool carrier = slot == kMoveSlot;
    const int hp = pet(ctx, kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    CHECK(move.id == (carrier ? kMove : kBasic) && move.critical_strike_rate == 0,
          "the actual selected move keeps the harness zero-crit fixture default");
    NaturalSamples samples(ctx);
    SbsRng witness(ctx.rng());
    CHECK(!ctx.binary_chance_replay, "no resolver already occupies the battle");
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    play(fight, Action::SelectSkill, slot);
    const auto classified = ctx.binary_chance_replay->classified_draws;
    const auto sampled = ctx.binary_chance_replay->sampled_draws;
    ctx.binary_chance_replay.reset(); // Nothing observational is live at admission.
    CHECK_EQ(samples.accuracy.size(), std::size_t(carrier), "the real non-must-hit 34399 rolls accuracy, ordinary must-hit does not");
    if (carrier) {
        const auto& a = samples.accuracy.front();
        CHECK(a.point.options[0].weight == 95 && a.outcome == 1 && a.modulo == witness.next() % 100,
              "the complete 34399 naturally landed at its original 95% on the selected seed");
    }
    CHECK_EQ(samples.crit.size(), std::size_t(expected_pct != 0), "zero-base attacks only sample the crit site if the actual writer supplies odds");
    int critical = 0;
    if (expected_pct != 0) {
        const auto& c = samples.crit.front();
        CHECK_EQ(c.point.options[0].weight, std::uint32_t(expected_pct * 100),
                 "696_SAMPLED_CRIT_ODDS: actual engine critical successes per 10,000 must reflect the previous use count and active slot");
        CHECK_EQ(c.modulo, witness.next() % 10000, "accuracy, when present, precedes the actual crit draw in this lane");
        critical = c.outcome;
    }
    CHECK_EQ(ctx.ws.crit_rate_add[kOwner], static_cast<float>(expected_pct), "the observed odds also match the original round writer's percentage points");
    CHECK(classified == std::uint64_t(carrier + (expected_pct > 0)) && sampled == 1,
          "actual hit uses only the expected accuracy and crit draws plus one red damage variance");
    const int variance = 217 + witness.next() % 39;
    CHECK(witness.state() == ctx.rng().state() && witness.draw_count() == ctx.rng().draw_count(),
          "this lane's own actual RNG cursor agrees with all observed draws and variance");
    const int base = static_cast<int>((0.84 * 100.0 / 100.0 * move.power + 2) * variance / 255.0);
    const int red = hp - pet(ctx, kFoe).hp();
    CHECK(move.pp == pp - 1 && red > 0 && ctx.ws.raw_attack_damage[kOwner] == red && red == base * (critical ? 2 : 1) &&
          ctx.crit_happened[kOwner] == bool(critical), "real PP, HP, ordinary variance and sampled critical outcome reconcile exactly");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_SKILL_USED && ev.actor == kOwner && ev.skill_id == move.id;
    }), 1, "the original complete move really executed");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_TAKE_DAMAGE && ev.actor == kOwner && ev.target == kFoe &&
               ev.damage_kind == static_cast<int>(DamageKind::NORMAL) && ev.amount == red;
    }), 1, "the actual ordinary red event agrees with the sampled crit result");
    CHECK_EQ(battle_int_slot(ctx, kUses).value_or(0), uses_after, "only an actual landed original carrier use increments the typed side count");
    return {std::move(samples.accuracy), std::move(samples.crit), base, red, uses_after};
}

void describe(std::string_view label, const Shot& s) {
    std::cout << "[696] " << label << ": accuracy=" << (s.accuracy.empty() ? -1 : s.accuracy.front().modulo) << " crit=";
    if (s.crit.empty()) std::cout << "none";
    else std::cout << s.crit.front().point.options[0].weight << "/10000 draw=" << s.crit.front().modulo << "->" << s.crit.front().outcome;
    std::cout << " base=" << s.base << " red=" << s.red << " uses=" << s.uses << std::endl;
}

Arm prepare(Source& fight) {
    const auto& ctx = fight.context();
    check_carriers(ctx);
    CHECK(!node(ctx) && ctx.plugin_storage.empty(), "no test-created counter or writer before a genuine cast");
    switch_to(fight, kOtherCarrierSlot);
    const Arm arm{ctx.roundCount, ctx.round_effect_valid_id[kOwner]};
    describe("first 34399 from later roster slot; no self boost", attack(fight, kMoveSlot, 0, 1));
    check_armed(ctx, arm, 1);
    describe("later carrier's basic is still unboosted", attack(fight, kBasicSlot, 0, 1));
    switch_to(fight, kCarrierSlot);
    describe("first active basic before clone", attack(fight, kBasicSlot, 10, 1));
    describe("second 34399 samples old 10% then increments", attack(fight, kMoveSlot, 10, 2));
    check_armed(ctx, arm, 2);
    return arm;
}

void switch_probe(auto& fight, Arm arm) {
    const auto& ctx = fight.context();
    switch_to(fight, kOtherCarrierSlot);
    CHECK(ctx.round_effect_valid_id[kOwner] != arm.epoch && ctx.ws.crit_rate_add[kOwner] == 0.0f,
          "switching off the bound slot disables the boost write despite a later carrier also knowing 34399");
    check_armed(ctx, arm, 2);
    describe("switched-away zero-crit basic", attack(fight, kBasicSlot, 0, 2));
    check_armed(ctx, arm, 2);
    switch_to(fight, kCarrierSlot);
    describe("actual return resumes 20% on original slot", attack(fight, kBasicSlot, 20, 2));
    check_armed(ctx, arm, 2);
}

struct Step { int move, odds, uses; };
constexpr std::array continuation{Step{kBasicSlot, 20, 2}, Step{kMoveSlot, 20, 3}, Step{kBasicSlot, 30, 3},
                                 Step{kMoveSlot, 30, 4}, Step{kBasicSlot, 30, 4}};

void test_696() {
    const auto teams = fixture();
    Source mother(teams, kSeed), direct(teams, kSeed);
    const Arm arm = prepare(mother), control = prepare(direct);
    CHECK(arm == control, "same-seed independent original uses bound the same file-backed roster slot and epoch");
    const auto& root = mother.context();
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "independent copy point has the actual use count 2, historical 10% and entire tape");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    for (const auto* branch : {&replay, &other}) {
        check_armed(*branch, arm, 2);
        parked.matches(*branch, "both admitted branches retain the genuine permanent node, typed counter and prior sampled odds");
    }
    std::cout << "[696] clone admission: round=" << replay.roundCount << " uses=2 armed=1 carrier slot=0 last add=10" << std::endl;
    switch_probe(*sibling, arm);
    parked.matches(root, "sibling switching and natural rolls did not advance the source");
    parked.matches(replay, "sibling switching did not touch the replay's permanent writer or count");
    parked.matches(direct.context(), "sibling switching did not touch straight play");
    const AuditCheckpoint switched(other);

    for (const auto& step : continuation) {
        const int round = replay.roundCount;
        const AuditCheckpoint before(replay);
        const auto straight = attack(direct, step.move, step.odds, step.uses);
        before.matches(replay, "straight continuation cannot advance the copied counter before its own crit roll");
        const auto replayed = attack(*fork, step.move, step.odds, step.uses);
        CHECK(straight == replayed, "paired same-seed actual odds, samples, PP and resulting critical or normal red agree");
        check_armed(replay, arm, step.uses);
        AuditCheckpoint(direct.context()).matches(replay, "matching HP, PP, stages, raw timers, buckets, typed keys, RNG and tape");
        parked.matches(root, "continuing the cap sequence leaves the source untouched");
        switched.matches(other, "continuing the cap sequence leaves the alternate switch test untouched");
        describe("continuation round " + std::to_string(round), replayed);
    }
    CHECK(battle_int_slot(replay, kUses) == 4 && kStartPct + kStep * (4 - 1) > kCap &&
          replay.ws.crit_rate_add[kOwner] == static_cast<float>(kCap),
          "a fourth genuine use keeps the next sample at the exact 30% cap");
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_696();
}
