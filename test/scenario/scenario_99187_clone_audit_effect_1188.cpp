// Native 1188 on full 28245 [1188:4,8,3]: actual damage applies Sleep,
// or a separate absolute ROUND_START bridge drains one third at expiry.
// Keep the legacy TEAM watcher, ON_STAGE bridge and typed 0/1/2 contract.
#include "clone_audit_stored_checkpoint.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kReserve = 1;
constexpr int kEffect = 1188, kMove = 28245, kWard = 28169, kBasic = 10037, kStrong = 10140;
constexpr int kAgility = 20017, kPink = 19781, kShield = 20059;
constexpr int kCastSlot = 0, kBasicSlot = 1, kStrongSlot = 2, kShieldSlot = 3, kWardSlot = 0, kAgilitySlot = 3, kPinkSlot = 4;
constexpr int kWindow = 4, kDenom = 3, kSleep = static_cast<int>(AbnormalStatusId::Sleep);
constexpr int kKey = 990118801 + kOwner, kOwnerHp = 6000, kFoeHp = 3600;
constexpr unsigned kSeed = 1234u;
constexpr State kTiming = State::BATTLE_ROUND_START;
static_assert(kSleep == 8);

std::array<SeerRobot, 2> fixture(bool pink_only = false) {
    const auto owner = scenario::make_pet(1, "sleep caster", {kMove, kBasic, kStrong, kShield, kBasic}, 70, 100, kOwnerHp);
    const auto reserve = scenario::make_pet(2, "replacement", {kBasic, kBasic, kStrong, kShield, kBasic}, 80, 100, kOwnerHp);
    const auto foe = scenario::make_pet(3, "real hitter", {kWard, kBasic, kStrong, kAgility, kPink},
                                        200, pink_only ? 20 : 1200, kFoeHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int flag(const BattleContext& ctx) { return battle_int_slot(ctx, kKey).value_or(-1); }

const Effect& cast_effect(const BattleContext& ctx) {
    return pet(ctx, kOwner).skills[kCastSlot].effectBranches().at(SkillExecResult::HIT).front().effect;
}

struct Arm { int cast, expiry, watcher; bool operator==(const Arm&) const = default; };

const ContinuousEffect* bridge(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, n] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (n.getEffectId() != kEffect || n.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!found, "the original same-source ROUND_START bridge is replaced, not stacked");
        found = &n;
    }
    return found;
}

void check_bridge(const BattleContext& ctx, Arm arm) {
    const auto* n = bridge(ctx);
    CHECK(n, "the original permanent ROUND_START bridge exists");
    const auto& e = *n->getEffect();
    CHECK(n->getTriggerState() == kTiming && n->owner() == kOwner && n->source_id_ == kEffect &&
          n->getRegisteredRound() == arm.cast && n->getDurationRounds() == -1 && e.left_round == -1 &&
          n->scope_ == EffectScope::ON_STAGE && n->valid_id_ == ctx.round_effect_valid_id[kOwner] &&
          !n->once_ && !n->isRoundEffect() && !n->isExpired(ctx.roundCount),
          "the bridge keeps the true owner, source, epoch, cast round and permanent lifetime");
    CHECK((e.logic == cast_effect(ctx).logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, 0, arm.expiry, 0, kDenom} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{6} &&
           e.args.int_args == e.args.owned_int_args.data() && e.args.vec_offsets == e.args.owned_vec_offsets.data() &&
           e.args.vec_sizes == e.args.owned_vec_sizes.data()), "the original six ints and absolute expiry share the audited cast through the owned tag");
}

int check_watcher(const BattleContext& ctx, int start, bool present = true) {
    const auto& ws = ctx.event_center_.watchers();
    CHECK(ws.size() == std::size_t(present) && ctx.event_center_.watch_count(EventType::EVENT_TAKE_DAMAGE) == int(present) &&
          ctx.event_center_.quiescent(), "only the real TAKE_DAMAGE watcher may be present at a legal decision");
    if (!present) return 0;
    const auto& [handle, w] = *ws.begin();
    CHECK(handle > 0 && w.type == EventType::EVENT_TAKE_DAMAGE && w.owner == kOwner && w.register_round == start &&
          w.duration_rounds == kWindow && !w.once && w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 &&
          w.source_effect_id == 0 && w.fn && *w.fn && w.clone_copyable,
          "the value-only watcher keeps the original TEAM scope, four-round duration, once=false and zero metadata");
    return handle;
}

struct AuditCheckpoint {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::vector<std::array<int, 10>> watchers;

    static auto metadata(const BattleContext& ctx) {
        std::vector<std::array<int, 10>> out;
        for (const auto& [id, w] : ctx.event_center_.watchers()) {
            out.push_back({id, static_cast<int>(w.type), w.owner, w.register_round, w.duration_rounds,
                           int(w.once), static_cast<int>(w.scope_), w.valid_id_, w.source_effect_id, int(w.clone_copyable)});
        }
        std::sort(out.begin(), out.end());
        return out;
    }
    explicit AuditCheckpoint(const BattleContext& ctx)
        : base(ctx), timers(ctx.abnormal_status_end_round), watchers(metadata(ctx)) {}
    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers, label << ": raw anomaly timers differ");
        CHECK(metadata(ctx) == watchers, label << ": actual watcher handles or metadata differ");
    }
};

void play(auto& fight, Action own = Action::Skip, int own_slot = 0, Action foe = Action::Skip, int foe_slot = 0) {
    const auto& ctx = fight.context();
    const int round = ctx.roundCount;
    submit(fight, kOwner, own, own_slot);
    submit(fight, kFoe, foe, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "genuine choices advanced exactly one round");
}

struct AccuracyObserver final : ChanceResolver {
    const BattleContext& ctx;
    mutable std::optional<SbsRng> before;
    std::vector<int> rolls;
    explicit AccuracyObserver(const BattleContext& c) : ctx(c) {}
    static bool is_cast_hit(const ChancePoint& p) {
        return p.kind == ChanceSiteKind::Engine && p.rule_id == static_cast<int>(EngineChanceRule::Accuracy) && p.actor == kOwner;
    }
    bool should_enumerate(const ChancePoint& p) const override {
        if (is_cast_hit(p)) before.emplace(ctx.rng());
        return false;
    }
    int choose(const ChancePoint&) override {
        CHECK(false, "the passive observer may not choose a hit");
        return 0;
    }
    void record_sample(const ChancePoint& p, int outcome) override {
        if (!is_cast_hit(p)) return;
        CHECK(before && p.target == kFoe && p.draw == ChanceDraw::LegacyModulo &&
              p.options == (std::vector<ChanceOption>{{1, 95}, {0, 5}}), "the actual 28245 accuracy gate kept its real 95% configuration");
        const int roll = before->next() % 100;
        CHECK(outcome == int(roll < 95) && before->state() == ctx.rng().state() &&
              before->draw_count() == ctx.rng().draw_count(), "the live cast used exactly the ordinary sampled accuracy draw");
        rolls.push_back(roll);
        before.reset();
    }
};

int ward_count(const BattleContext& ctx) {
    int count = 0;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != 1440 || t.target != kFoe) continue;
        CHECK(t.category == RuleCategory::IMMUNE && t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
              t.remaining_counts == 1, "real 28169 grants an actual one-use anomaly ward");
        ++count;
    }
    return count;
}

Arm cast(auto& fight, bool ward = false) {
    auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[kCastSlot];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto& e = cast_effect(ctx);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 95 && !move.must_hit &&
          move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty() && move.effectBranches().size() == 1 && hit.size() == 1,
          "use the intact SQLite 28245 single-clause carrier without changing accuracy, PP or hit behavior");
    CHECK((e.id == kEffect && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kWindow, kSleep, kDenom} && e.args.owned_vec_sizes.empty()),
          "original 1188 cast args are unchanged and untagged");
    const int foe_slot = ward ? kWardSlot : kAgilitySlot;
    const auto& foil = pet(ctx, kFoe).skills[foe_slot];
    if (ward) {
        const auto& h = foil.effectBranches().at(SkillExecResult::HIT);
        CHECK(foil.id == kWard && foil.must_hit && h.size() == 3 && h[0].effect.id == 585 && h[1].effect.id == 1440 && h[2].effect.id == 843,
              "the real 28169 ward and both original coeffects are intact");
    } else check_native(foil, 4, {4, 100, 2});
    const int r = ctx.roundCount, pp = move.pp, foil_pp = foil.pp, old_flag = flag(ctx);
    const auto from = ctx.tape_.samples().size();
    AccuracyObserver samples(ctx);
    CHECK(!ctx.binary_chance_replay, "only an observation-only roll recorder is scoped to this turn");
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    play(fight, Action::SelectSkill, kCastSlot, Action::SelectSkill, foe_slot);
    ctx.binary_chance_replay.reset();
    CHECK(samples.rolls.size() == 1 && samples.rolls.front() < 95 && move.pp == pp - 1 && foil.pp == foil_pp - 1,
          "the actual untouched cast naturally hit and both attribute moves spent PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_HIT && ev.actor == kOwner && ev.target == kFoe;
    }), 1, "real cast hit tape");
    CHECK(ctx.is_second_mover(kOwner), "a real faster opposing foil gives the original second-mover start offset");
    CHECK(flag(ctx) == 0 && !battle_int_slot(ctx, kKey + 1) && ward_count(ctx) == int(ward),
          "real cast resets only the caster's typed flag and only the actual ward arm has a ward");
    const Arm arm{r, r + 1 + kWindow, check_watcher(ctx, r)};
    check_bridge(ctx, arm);
    std::cout << "[1188] cast round=" << r << " accuracy=" << samples.rolls.front() << " flag=" << old_flag
              << "->0 watcher=" << arm.watcher << " absolute expiry=" << arm.expiry << std::endl;
    return arm;
}

enum class Response { Applies, Immune, None, Asleep, PinkOnly };

int incoming(auto& fight, int slot, Response expected, bool swap = false) {
    const auto& ctx = fight.context();
    const auto& defender = ctx.seerRobot[kOwner].elfPets[swap ? kReserve : ctx.on_stage[kOwner]];
    const auto& attacker = pet(ctx, kFoe);
    const auto& move = attacker.skills[slot];
    const int round = ctx.roundCount, hp = defender.hp(), pp = move.pp, old_flag = flag(ctx);
    const int bank = defender.shield_bank_.quantity_of(49);
    const int old_end = ctx.get_abnormal_status_end_round(kFoe, kSleep);
    const auto from = ctx.tape_.samples().size();
    play(fight, swap ? Action::ChoosePet : Action::Skip, swap ? kReserve : 0, Action::SelectSkill, slot);
    const bool hit = expected != Response::Asleep, pink = expected == Response::PinkOnly;
    const bool applied = expected == Response::Applies || pink;
    CHECK(move.pp == pp - int(hit), "real incoming attack paid PP only if Sleep allowed the action");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_HIT && ev.actor == kFoe && ev.target == kOwner;
    }), int(hit), "actual incoming attack hit tape, or no hit while asleep");
    int red = 0, fixed = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& ev : ctx.tape_.samples()[i].events) {
            if (ev.type != EventType::EVENT_TAKE_DAMAGE || ev.actor != kFoe || ev.target != kOwner) continue;
            if (ev.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += ev.amount;
            if (ev.damage_kind == static_cast<int>(DamageKind::FIXED)) fixed += ev.amount;
        }
    }
    if (pink) {
        const int raw = ctx.ws.raw_attack_damage[kFoe];
        CHECK(red == 0 && fixed == 250 && raw > 0 && raw <= bank && defender.shield_bank_.quantity_of(49) == bank - raw,
              "the genuine shield absorbed all red, leaving only actual attributed fixed damage to exercise the watcher");
    } else {
        CHECK(fixed == 0 && (hit ? red > 0 && red == ctx.ws.raw_attack_damage[kFoe] : red == 0),
              "use genuine normal red, not injected events or an attributed fixed substitute");
    }
    CHECK_EQ(hp - defender.hp(), red + fixed, "the actual incoming HP loss agrees with typed damage tape");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_ANOMALY_APPLIED && ev.actor == kOwner && ev.target == kFoe && ev.amount == kSleep;
    }), int(applied), "the original watcher applies Sleep once to the real incoming actor when permitted");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_ANOMALY_IMMUNED && ev.actor == kOwner && ev.target == kFoe && ev.amount == kSleep;
    }), int(expected == Response::Immune), "a genuine Modern ward blocks the actual attempted Sleep");
    if (expected == Response::Immune) CHECK_EQ(ward_count(ctx), 0, "that real blocked attempt consumed 1440");
    CHECK_EQ(flag(ctx), applied ? 1 : old_flag, "only an actual successful application marks the typed flag 1");
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe, kSleep), applied ? round + 2 : (old_end > round ? old_end : 0),
             "actual Sleep has its two-round raw timer and no extra application or refresh");
    return red + fixed;
}

void quiet(auto& fight, bool fallback) {
    const auto& ctx = fight.context();
    const int own_hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp(), old_flag = flag(ctx);
    const int drain = fallback ? kFoeHp / kDenom : 0;
    const int healed = std::min(kOwnerHp - own_hp, drain);
    const auto from = ctx.tape_.samples().size();
    const auto rng = ctx.rng().draw_count();
    play(fight);
    CHECK_EQ(foe_hp - pet(ctx, kFoe).hp(), drain,
             "1188_FALLBACK_ROUND_START_DRAIN: the actual expiry bridge drains one third of target max HP exactly once");
    CHECK_EQ(pet(ctx, kOwner).hp() - own_hp, healed, "the actual drain heals equivalently up to the caster's missing HP");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_TAKE_DAMAGE && ev.damage_kind == static_cast<int>(DamageKind::FIXED) &&
               ev.actor == kOwner && ev.target == kFoe && ev.state == static_cast<int>(kTiming) && ev.amount == drain;
    }), int(fallback), "the only drain actually lands as fixed damage at ROUND_START");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_HEAL_RESTORED && ev.target == kOwner && ev.amount == healed;
    }), int(healed > 0), "only actual restored HP emits the healing event");
    CHECK_EQ(ctx.rng().draw_count(), rng, "a quiet round or the actual bridge drain consumes no RNG draw");
    CHECK_EQ(flag(ctx), fallback ? 2 : old_flag, "fallback sets typed 2, while quiet rounds and flag 1 never rearm it");
    if (fallback) std::cout << "[1188] ROUND_START fallback: round=" << ctx.roundCount - 1 << " fixed=" << drain
                            << " heal=" << healed << " flag=" << old_flag << "->2" << std::endl;
}

void alternate_owner(auto& branch, Arm arm) {
    const auto& ctx = branch.context();
    CHECK(flag(ctx) == 0 && bridge(ctx) && check_watcher(ctx, arm.cast) == arm.watcher,
          "switch branch starts with the genuine untriggered copied window");
    const int damage = incoming(branch, kBasicSlot, Response::Applies, true);
    CHECK(ctx.on_stage[kOwner] == kReserve && !bridge(ctx) && check_watcher(ctx, arm.cast) == arm.watcher,
          "the real owner switch invalidates the ON_STAGE bridge but retains the original TEAM listener");
    CHECK(ctx.seerRobot[kOwner].elfPets[0].hp() < kOwnerHp && pet(ctx, kOwner).hp() == kOwnerHp - damage && flag(ctx) == 1,
          "old behavior: damage to the replacement still triggers the original TEAM callback and side flag");
    std::cout << "[1188] owner switch retained watcher " << arm.watcher << " and real Sleep; ON_STAGE bridge cleared" << std::endl;
}

void pink_only() {
    Source fight(fixture(true), kSeed);
    check_native(pet(fight.context(), kOwner).skills[kShieldSlot], 49, {50});
    check_native(pet(fight.context(), kFoe).skills[kPinkSlot], 93, {100, 250});
    play(fight, Action::SelectSkill, kShieldSlot);
    CHECK_EQ(pet(fight.context(), kOwner).shield_bank_.quantity_of(49), 50, "real setup skill creates the shield shielding red only");
    cast(fight);
    const int damage = incoming(fight, kPinkSlot, Response::PinkOnly);
    CHECK(damage == 250 && flag(fight.context()) == 1, "the original no-kind-filter watcher triggers on genuine fixed damage alone");
    std::cout << "[1188] fixed-only probe: zero delivered red, 250 fixed, true Sleep and flag=1" << std::endl;
}

void check_copy(const BattleContext& root, const BattleContext& copy, Arm arm, const AuditCheckpoint& parked) {
    check_bridge(copy, arm);
    CHECK(check_watcher(copy, arm.cast) == arm.watcher &&
          copy.event_center_.watchers().at(arm.watcher).fn == root.event_center_.watchers().at(arm.watcher).fn,
          "the admitted branch keeps the same real watcher handle and immutable scalar closure");
    parked.matches(copy, "the legal clone owns the exact typed flag, timers, registered bridge, watcher and tape");
}

void positive() {
    const auto teams = fixture();
    Source mother(teams, kSeed), direct(teams, kSeed);
    const Arm arm = cast(mother), straight_arm = cast(direct);
    CHECK(arm == straight_arm, "identical seeded cast metadata before red success");
    const int red = incoming(mother, kStrongSlot, Response::Applies);
    const int straight_red = incoming(direct, kStrongSlot, Response::Applies);
    const auto& root = mother.context();
    CHECK(red == straight_red && red > 0 && flag(root) == 1 && root.has_active_abnormal_status(kFoe, kSleep),
          "before cloning both real red events produced actual Sleep and typed 1");
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "same legal decision after genuine incoming red success");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(flag(replay), 1, "1188 clone retained the actual successful reaction flag");
    check_copy(root, replay, arm, parked);
    std::cout << "[1188] positive clone: incoming red=" << red << " raw Sleep end="
              << replay.get_abnormal_status_end_round(kFoe, kSleep) << " flag=1" << std::endl;

    for (auto response : {Response::Asleep, Response::None}) {
        const AuditCheckpoint control(direct.context());
        incoming(*fork, kBasicSlot, response);
        control.matches(direct.context(), "the positive clone did not advance straight play");
        parked.matches(root, "the positive clone did not change its mother");
        incoming(direct, kBasicSlot, response);
        AuditCheckpoint(direct.context()).matches(replay, "both the sleep-blocked and later resumed genuine attack agree");
    }
    CHECK(flag(replay) == 1 && replay.get_abnormal_status_end_round(kFoe, kSleep) == 0,
          "a later true red hit inside the witness interval did not apply Sleep a second time");
    while (replay.roundCount <= arm.expiry + 1) {
        quiet(*fork, false);
        quiet(direct, false);
        AuditCheckpoint(direct.context()).matches(replay, "success state declines fallback at and after the absolute expiry");
        parked.matches(root, "finishing the positive clone leaves the live source unchanged");
    }
    check_watcher(replay, arm.cast, false);
    check_bridge(replay, arm);
    std::cout << "[1188] positive continuation: blocked action, resumed red without repeat, no expiry drain; flag remains 1" << std::endl;
}

void fallback() {
    const auto teams = fixture();
    Source mother(teams, kSeed), direct(teams, kSeed);
    Arm arm = cast(mother, true);
    CHECK(arm == cast(direct, true), "the independent Ward setup reached the same genuine cast");
    const int red = incoming(mother, kStrongSlot, Response::Immune);
    const int straight_red = incoming(direct, kStrongSlot, Response::Immune);
    const auto& root = mother.context();
    CHECK(red == straight_red && red >= kFoeHp / kDenom && flag(root) == 0 && !root.has_any_active_abnormal_status(kFoe),
          "genuine red wounded the caster enough, yet the real ward blocked Sleep and preserved typed 0");
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "same legal ward-blocked decisions before clone");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    check_copy(root, replay, arm, parked);
    check_copy(root, other, arm, parked);
    std::cout << "[1188] fallback clone: ward consumed, red=" << red << " flag=0, raw Sleep=0, expiry=" << arm.expiry << std::endl;
    alternate_owner(*sibling, arm);
    parked.matches(root, "the switch leaves the untriggered mother unchanged");
    parked.matches(replay, "the switch leaves the untriggered replay unchanged");
    parked.matches(direct.context(), "the switch leaves independent straight play unchanged");
    const AuditCheckpoint switched(other);

    // Damage the foe before draining it, to distinguish max-HP from current-HP arithmetic.
    play(*fork, Action::SelectSkill, kBasicSlot);
    play(direct, Action::SelectSkill, kBasicSlot);
    CHECK(pet(replay, kFoe).hp() < kFoeHp && flag(replay) == 0, "actual outgoing red wounds the foe without satisfying the incoming watcher");
    AuditCheckpoint(direct.context()).matches(replay, "wounded-target max-HP denominator setup agrees");

    const auto quiet_pair = [&](bool drain) {
        const AuditCheckpoint before(replay);
        quiet(direct, drain);
        before.matches(replay, "straight continuation cannot advance the copied bridge before its ROUND_START");
        quiet(*fork, drain);
        AuditCheckpoint(direct.context()).matches(replay, "matched quiet or fallback round with typed storage and tape");
        parked.matches(root, "the copied expiry cannot advance the ward-blocked mother");
        switched.matches(other, "the copied expiry cannot advance the switched sibling");
    };
    while (replay.roundCount < arm.cast + kWindow) quiet_pair(false);
    CHECK_EQ(check_watcher(replay, arm.cast), arm.watcher, "at the expiry decision the existing watcher has not yet been cleaned up");
    incoming(*fork, kBasicSlot, Response::None);
    incoming(direct, kBasicSlot, Response::None);
    CHECK(flag(replay) == 0 && replay.roundCount == arm.expiry && !replay.has_any_active_abnormal_status(kFoe),
          "expired watcher ignores real red before the bridge's separate absolute expiry");
    AuditCheckpoint(direct.context()).matches(replay, "actual late incoming red consumes PP but neither watcher nor fallback advances early");
    check_watcher(replay, arm.cast, false);
    check_bridge(replay, arm);
    quiet_pair(true);
    quiet_pair(false);

    const Arm reset = cast(*fork), reset_control = cast(direct);
    CHECK(reset == reset_control && reset.watcher != arm.watcher && reset.expiry > arm.expiry && flag(replay) == 0,
          "the actual recast resets typed 2 to 0 and writes a freshly timed bridge with a new watcher");
    AuditCheckpoint(direct.context()).matches(replay, "recast replaced the same source bridge and reset the absolute expiry");
    arm = reset;
    while (replay.roundCount < arm.expiry) quiet_pair(false);
    quiet_pair(true);
    quiet_pair(false);
    check_watcher(replay, arm.cast, false);
    check_bridge(replay, arm);
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    positive();
    fallback();
    pink_only();
}
