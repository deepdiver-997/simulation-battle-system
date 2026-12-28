// Native 470: original 22697 [470:5,60,2] arms both ON_SKILL_HIT lanes.
// Park after a real attack rolls Burn, then compare genuine continuations.
// A passive observer records the ordinary RNG stream; it never picks an outcome.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kOther = 1;
constexpr int kMove = 22697, kBasic = 10037, kQuick = 11043, kAgility = 20017, kMissMove = 11041, kWard = 28169;
constexpr int kEffect = 470, kRounds = 5, kChance = 60, kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kHp = 8000, kCastSlot = 0, kBasicSlot = 1, kQuickSlot = 2, kAttrSlot = 3, kMissSlot = 4;
constexpr int kWardSlot = 0, kFoeQuickSlot = 4, kSkip = -1;
constexpr unsigned kSeed = 1236u;
constexpr auto kFirst = State::BATTLE_FIRST_ON_SKILL_HIT, kSecond = State::BATTLE_SECOND_ON_SKILL_HIT;
constexpr std::array kLanes{kFirst, kSecond};
static_assert(kBurn == 2);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "burn caster", {kMove, kBasic, kQuick, kAgility, kMissMove}, 100, 100, kHp);
    const auto reserve = scenario::make_pet(2, "replacement", {kBasic, kBasic, kQuick, kAgility, kMissMove}, 120, 100, kHp);
    const auto foe = scenario::make_pet(3, "burn target", {kWard, kBasic, kBasic, kAgility, kQuick}, 200, 100, kHp);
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
    return pet(ctx, kOwner).skills[kCastSlot].effectBranches().at(SkillExecResult::HIT).front().effect;
}

void check_carriers(const BattleContext& ctx) {
    const auto& own = pet(ctx, kOwner);
    const auto& move = own.skills[kCastSlot];
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 100 && move.must_hit &&
          move.maxPP == 10 && move.pp == 10 && move.priority == 0 && move.carryEffects.empty() &&
          move.effectBranches().size() == 1 && move.effectBranches().at(SkillExecResult::HIT).size() == 1,
          "use the whole original single-clause 22697 carrier without changing any hit or PP rule");
    const auto& e = cast_effect(ctx);
    CHECK((e.id == kEffect && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kRounds, kChance, kBurn} && e.args.owned_vec_offsets.empty() &&
           e.args.owned_vec_sizes.empty()), "the native 470 cast keeps the complete, untagged DB payload");
    const auto& basic = own.skills[kBasicSlot];
    const auto& quick = own.skills[kQuickSlot];
    const auto& miss = own.skills[kMissSlot];
    CHECK(basic.id == kBasic && basic.must_hit && basic.priority == 0 && basic.effectBranches().empty() &&
          quick.id == kQuick && quick.must_hit && quick.priority == 1 && quick.effectBranches().empty() &&
          miss.id == kMissMove && !miss.must_hit && miss.accuracy == 70 && miss.effectBranches().empty(),
          "probe with genuine effect-free attacks, including natural priority and the original 70%-accuracy move");
    check_native(own.skills[kAttrSlot], 4, {4, 100, 2});
    const auto& ward = pet(ctx, kFoe).skills[kWardSlot];
    const auto& ward_hit = ward.effectBranches().at(SkillExecResult::HIT);
    CHECK(ward.id == kWard && ward.must_hit && ward.priority == 1 && ward_hit.size() == 3 &&
          ward_hit[0].effect.id == 585 && ward_hit[1].effect.id == 1440 && ward_hit[2].effect.id == 843,
          "keep all original 28169 coeffects for the genuine Modern ward control");
}

const ContinuousEffect* live_tick(const BattleContext& ctx, State lane) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, n] : ctx.skills_effects.at(lane, kOwner)) {
        if (n.getEffectId() != kEffect || n.isExpired(ctx.roundCount) ||
            n.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!found, "at most one original 470 node per action lane");
        found = &n;
    }
    return found;
}

void check_nodes(const BattleContext& ctx, int start) {
    for (State lane : kLanes) {
        const auto* n = live_tick(ctx, lane);
        CHECK(n, "both original ON_SKILL_HIT nodes are live");
        const auto& e = *n->getEffect();
        CHECK(n->getTriggerState() == lane && n->owner() == kOwner && n->source_id_ == kEffect &&
              n->getRegisteredRound() == start && n->getDurationRounds() == kRounds && e.left_round == kRounds &&
              n->scope_ == EffectScope::ON_STAGE && n->valid_id_ == ctx.round_effect_valid_id[kOwner] &&
              n->isRoundEffect() && !n->once_, "the helper's timing, five-round lifetime, owner, source and epoch are unchanged");
        CHECK((e.logic == cast_effect(ctx).logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, kChance, kBurn} &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{4} &&
               e.args.vec_count == 1 && e.args.int_count == 4 && e.args.int_args == e.args.owned_int_args.data() &&
               e.args.vec_offsets == e.args.owned_vec_offsets.data() && e.args.vec_sizes == e.args.owned_vec_sizes.data()),
              "the four owned runtime ints and shape tag keep the same registered native function");
    }
}

int ward_count(const BattleContext& ctx) {
    int count = 0;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.target != kFoe || t.source_effect_id != 1440) continue;
        CHECK(t.category == RuleCategory::IMMUNE && t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
              t.remaining_counts == 1, "the genuine 28169 contributes one Modern anomaly ward charge");
        ++count;
    }
    return count;
}

struct NaturalDraw {
    ChancePoint point;
    int outcome, modulo;
    bool operator==(const NaturalDraw&) const = default;
};

struct NaturalSamples final : ChanceResolver {
    const BattleContext& ctx;
    mutable std::optional<SbsRng> prior;
    std::vector<NaturalDraw> native, accuracy;

    explicit NaturalSamples(const BattleContext& battle) : ctx(battle) {}
    static bool is_native(const ChancePoint& p) { return p.kind == ChanceSiteKind::NativeSkill && p.rule_id == kEffect; }
    static bool is_accuracy(const ChancePoint& p) {
        return p.kind == ChanceSiteKind::Engine && p.rule_id == static_cast<int>(EngineChanceRule::Accuracy) && p.actor == kOwner;
    }
    bool should_enumerate(const ChancePoint& p) const override {
        if (is_native(p) || is_accuracy(p)) prior.emplace(ctx.rng());
        return false;
    }
    int choose(const ChancePoint&) override {
        CHECK(false, "the passive observer must never choose or force an outcome");
        return 0;
    }
    void record_sample(const ChancePoint& p, int outcome) override {
        if (!is_native(p) && !is_accuracy(p)) return;
        CHECK(prior && p.draw == ChanceDraw::LegacyModulo && p.options.size() == 2 && p.options[0].id == 1 &&
              p.options[1].id == 0 && p.options[0].weight + p.options[1].weight == 100,
              "the actual observed gate is the original legacy two-outcome draw");
        const int roll = prior->next() % 100; // A copy only; never advance the battle RNG here.
        CHECK(outcome == int(roll < static_cast<int>(p.options[0].weight)) && prior->state() == ctx.rng().state() &&
              prior->draw_count() == ctx.rng().draw_count(), "the natural outcome uses exactly one ordinary battle draw");
        (is_native(p) ? native : accuracy).push_back({p, outcome, roll});
        prior.reset();
    }
};

struct TurnResult {
    std::vector<NaturalDraw> rolls, accuracy;
    std::array<int, 2> red{};
    std::vector<std::pair<int, int>> uses;
    int burn_hp = 0, new_end = 0, expired = 0;
    std::uint64_t draw_count = 0;
    bool operator==(const TurnResult&) const = default;
};

TurnResult turn(auto& fight, int own_slot, int foe_slot, std::optional<State> tick = {}, bool miss = false, bool swap = false) {
    auto& ctx = fight.context();
    const int round = ctx.roundCount, end_before = ctx.get_abnormal_status_end_round(kFoe, kBurn);
    const auto& own = ctx.seerRobot[kOwner].elfPets[swap ? kOther : ctx.on_stage[kOwner]];
    const auto& foe = pet(ctx, kFoe);
    const auto& move = own.skills[own_slot];
    const int pp = move.pp, foe_pp = foe_slot == kSkip ? 0 : foe.skills[foe_slot].pp;
    const int own_hp = own.hp(), foe_hp = foe.hp(), ward = ward_count(ctx);
    const auto start = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    NaturalSamples samples(ctx);
    CHECK(!ctx.binary_chance_replay, "no existing chance resolver is replaced");
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    submit(fight, kOwner, swap ? Action::ChoosePet : Action::SelectSkill, swap ? kOther : own_slot);
    submit(fight, kFoe, foe_slot == kSkip ? Action::Skip : Action::SelectSkill, foe_slot == kSkip ? 0 : foe_slot);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round + 1 && move.pp == pp - int(!swap) &&
          (foe_slot == kSkip || foe.skills[foe_slot].pp == foe_pp - 1), "each legal turn advanced once and retained ordinary PP costs");
    CHECK_EQ(samples.native.size(), tick ? 1u : 0u,
             "470_LANDED_ROLL_COUNT: a real landed attack in the surviving selected node samples 470 exactly once");
    if (tick) {
        const auto& p = samples.native.front().point;
        CHECK(p.round == round && p.state == *tick && p.actor == kOwner && p.target == kFoe && p.subsite_id == 0 &&
              p.percent == kChance && p.options[0].weight == kChance,
              "the draw is the real native 60% site in the actual hit lane; state=" << static_cast<int>(p.state)
              << " expected=" << static_cast<int>(*tick) << " round=" << round);
    }
    CHECK_EQ(samples.accuracy.size(), miss ? 1u : 0u, "only the optional non-must-hit attack uses the real accuracy gate");
    if (miss) {
        CHECK(samples.accuracy.front().point.options[0].weight == 70 && samples.accuracy.front().outcome == 0,
              "the original 70% attack naturally missed without forcing a draw");
    }

    TurnResult out{std::move(samples.native), std::move(samples.accuracy)};
    out.draw_count = ctx.rng().draw_count() - start;
    int owner_hits = 0, invalid = 0, applied = 0, immune = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_USED) out.uses.emplace_back(e.actor, e.skill_id);
            if (e.type == EventType::EVENT_HIT && e.actor == kOwner && e.target == kFoe) ++owner_hits;
            if (e.type == EventType::EVENT_SKILL_INVALID && e.actor == kOwner && e.target == kFoe) ++invalid;
            if (e.type == EventType::EVENT_ANOMALY_EXPIRED && e.target == kFoe && e.amount == kBurn) ++out.expired;
            if (e.actor == kOwner && e.target == kFoe && e.amount == kBurn) {
                if (e.type == EventType::EVENT_ANOMALY_APPLIED) ++applied;
                if (e.type == EventType::EVENT_ANOMALY_IMMUNED) ++immune;
            }
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.actor >= 0 && e.actor <= 1 && e.target == 1 - e.actor &&
                e.damage_kind == static_cast<int>(DamageKind::NORMAL)) out.red[e.actor] += e.amount;
            if (e.actor == kFoe && e.target == kFoe && e.damage_kind == static_cast<int>(DamageKind::TRUE_DMG)) {
                out.burn_hp += e.amount; // ACTION_START attributes periodic damage to the carrier itself.
            }
        }
    }
    const bool rolled_win = !out.rolls.empty() && out.rolls.front().outcome == 1;
    const bool landed_burn = rolled_win && !ward;
    const bool owner_damage = move.type != SkillType::Attribute && !swap && !miss;
    CHECK(owner_hits == int(!swap && !miss) && invalid == int(miss) && (out.red[kOwner] > 0) == owner_damage,
          "real HIT/miss events and red damage match the actual action");
    CHECK_EQ(std::count(out.uses.begin(), out.uses.end(), std::pair{kOwner, move.id}), int(!swap), "the expected original move really executed");
    CHECK(applied == int(landed_burn) && immune == int(rolled_win && ward),
          "only a successful unwarded natural roll applies or refreshes the real Burn");
    if (ward && foe_slot != kWardSlot) CHECK_EQ(ward_count(ctx), int(!rolled_win), "only the actual successful attempt consumes the Modern ward");
    const bool new_burn_before_foe = landed_burn && tick == kFirst;
    // The engine processes ACTION_START status damage before deciding whether a side skipped its skill.
    const int want_tick = (end_before > round || new_burn_before_foe) ? kHp / 8 : 0;
    CHECK_EQ(out.burn_hp, want_tick, "Burn takes exactly one eighth max HP at the real target action start while active");
    CHECK_EQ(own_hp - own.hp(), out.red[kFoe], "owner HP matches actual opposing red damage");
    CHECK_EQ(foe_hp - foe.hp(), out.red[kOwner] + out.burn_hp, "target HP separates real attack damage from the Burn tick");
    out.new_end = ctx.get_abnormal_status_end_round(kFoe, kBurn);
    CHECK_EQ(out.new_end, landed_burn ? round + 2 : (end_before > round ? end_before : 0),
             "success refreshes the raw two-round timer; failure cannot reset or extend it");
    CHECK_EQ(out.expired, int(!landed_burn && end_before > 0 && end_before <= round), "natural cleanup emits the genuine expiry event once");
    return out;
}

int arm(Source& fight, bool ward = false) {
    check_carriers(fight.context());
    const int round = fight.context().roundCount;
    const auto planted = turn(fight, kCastSlot, ward ? kWardSlot : kAttrSlot);
    const std::pair<int, int> first{kFoe, ward ? kWard : kAgility}, second{kOwner, kMove};
    CHECK((planted.uses == std::vector{first, second} && planted.draw_count == 0),
          "both real attribute moves ran in order, and casting 22697 itself uses no 470 draw");
    CHECK_EQ(ward_count(fight.context()), int(ward), "only actual 28169 grants the Modern ward");
    check_nodes(fight.context(), round + 1);
    return round + 1;
}

struct Step { int owner_slot, foe_slot; std::optional<State> lane; };
constexpr std::array continuation{Step{kQuickSlot, kBasicSlot, kFirst}, Step{kAttrSlot, kSkip, {}},
    Step{kBasicSlot, kFoeQuickSlot, kSecond}, Step{kQuickSlot, kSkip, kSecond},
    Step{kBasicSlot, kBasicSlot, {}}, Step{kBasicSlot, kBasicSlot, {}}};

void describe(int round, const TurnResult& r) {
    std::cout << "[470] round=" << round << " native=";
    if (r.rolls.empty()) std::cout << "none";
    else std::cout << r.rolls.front().modulo << "->" << r.rolls.front().outcome
                   << (r.rolls.front().point.state == kFirst ? " FIRST" : " SECOND");
    std::cout << " accuracy=" << (r.accuracy.empty() ? -1 : r.accuracy.front().modulo)
              << " red=" << r.red[0] << '/' << r.red[1] << " burn HP=" << r.burn_hp
              << " raw end=" << r.new_end << " expiry=" << r.expired << " draws=" << r.draw_count << std::endl;
}

void test_470() {
    const auto teams = fixture();
    Source mother(teams, kSeed), direct(teams, kSeed), warded(teams, kSeed);
    const int start = arm(mother), direct_start = arm(direct);
    CHECK_EQ(direct_start, start, "independent actual arm starts at the same round");
    const auto first = turn(mother, kBasicSlot, kBasicSlot, kSecond);
    const auto first_direct = turn(direct, kBasicSlot, kBasicSlot, kSecond);
    CHECK(first == first_direct && first.rolls.front().outcome == 1 && first.new_end == start + 2,
          "both unforced pre-clone attacks really landed and procced a true Burn timer");
    describe(start, first);
    const auto& root = mother.context();
    check_nodes(root, start);
    CHECK(root.has_active_abnormal_status(kFoe, kBurn) && !root.has_active_abnormal_status(kOwner, kBurn),
          "the real Burn is active only on the actual target at the branch point");
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "independent same-seed attacks reached the exact same legal post-proc decision");

    auto fork = mother.clone();
    auto alternate = mother.clone();
    auto switched = mother.clone();
    const auto& replay = fork->context();
    const auto& alt = alternate->context();
    const auto& other = switched->context();
    for (const auto* branch : {&replay, &alt, &other}) {
        CHECK(branch->has_active_abnormal_status(kFoe, kBurn) &&
              branch->get_abnormal_status_end_round(kFoe, kBurn) == first.new_end, "the clone retains the target's actual applied Burn timer");
        check_nodes(*branch, start);
        parked.matches(*branch, "admitted decision preserves both native ticks, real Burn and complete tape history");
    }
    std::cout << "[470] clone admission: round=" << replay.roundCount << " Burn end=" << first.new_end << " both native lanes live" << std::endl;
    const auto actual_miss = turn(*alternate, kMissSlot, kSkip, {}, true);
    CHECK(actual_miss.draw_count == 1 && actual_miss.rolls.empty(), "a genuine miss consumed only its accuracy roll, not a 470 draw");
    describe(start + 1, actual_miss);
    const auto swap = turn(*switched, kBasicSlot, kBasicSlot, {}, false, true);
    CHECK(other.on_stage[kOwner] == kOther && !live_tick(other, kFirst) && !live_tick(other, kSecond) && swap.burn_hp == kHp / 8,
          "actual caster switch removes its ON_STAGE nodes while the foe still suffers the previously applied Burn");
    const auto follow = turn(*switched, kQuickSlot, kBasicSlot);
    CHECK(follow.red[kOwner] > 0 && follow.rolls.empty(), "the genuine replacement attack does not inherit the window");
    std::cout << "[470] switched sibling: both nodes gone, old Burn tick retained, replacement attack sampled no 470" << std::endl;
    parked.matches(root, "neither alternate action changed the live original");
    parked.matches(replay, "neither alternate action changed replay");
    parked.matches(direct.context(), "neither alternate action changed straight play");
    const AuditCheckpoint missed(alt), replaced(other);

    arm(warded, true);
    const auto blocked = turn(warded, kBasicSlot, kBasicSlot, kSecond);
    CHECK(blocked.rolls.front().outcome == 1 && blocked.new_end == 0 && ward_count(warded.context()) == 0,
          "real 28169 absorbs the first naturally successful Modern Burn attempt without stopping the attack");
    std::cout << "[470] ward control: natural success, one ward consumed, no Burn timer" << std::endl;

    int wins = 0, losses = 0, expiries = 0;
    for (const auto& step : continuation) {
        const int round = replay.roundCount;
        const AuditCheckpoint before(replay);
        const auto straight = turn(direct, step.owner_slot, step.foe_slot, step.lane);
        before.matches(replay, "straight play cannot advance the admitted replay before the next attack");
        const auto played = turn(*fork, step.owner_slot, step.foe_slot, step.lane);
        CHECK(straight == played, "same-seed natural rolls, damage, raw timer and action sequence agree");
        if (step.owner_slot == kAttrSlot) CHECK_EQ(played.draw_count, 0u, "a real attribute use while the nodes are live draws nothing");
        for (const auto& draw : played.rolls) (draw.outcome ? wins : losses)++;
        expiries += played.expired;
        if (replay.roundCount < start + kRounds) check_nodes(replay, start);
        else CHECK(!live_tick(replay, kFirst) && !live_tick(replay, kSecond), "both original windows expire without rearming");
        AuditCheckpoint(direct.context()).matches(replay, "paired HP, PP, stages, raw timers, buckets, RNG and tape");
        parked.matches(root, "continuation did not touch the parked mother's Burn or window");
        missed.matches(alt, "continuation did not touch the independently missed attack");
        replaced.matches(other, "continuation did not touch the switched sibling");
        describe(round, played);
    }
    CHECK(wins > 0 && losses > 0 && expiries > 0 && replay.get_abnormal_status_end_round(kFoe, kBurn) == 0,
          "the natural fixture observes both proc outcomes and actual Burn cleanup after genuine window expiry");
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_470();
}
