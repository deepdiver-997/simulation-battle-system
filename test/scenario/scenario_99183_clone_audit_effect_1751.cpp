// 1751: full 24892 [43,1751]. Real 43 heals a genuinely wounded owner,
// and a true red hit partially consumes the source-175100 shield before cloning.
// Preserve the old TEAM watcher's actual predicate on the current owner pet,
// including retaliation on a foreign shield break after the owner switches.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kLead = 0, kReserve = 1;
constexpr int kEffect = 1751, kMove = 24892, kBasic = 10037, kStrong = 10140, kForeignShieldMove = 20059;
constexpr int kMoveSlot = 0, kBasicSlot = 1, kStrongSlot = 2;
constexpr int kShieldSource = 175100 + kOwner, kForeignSource = 49;
constexpr int kShield = 600, kForeignShield = 50, kFixed = 300, kChance = 50, kHp = 4000;
constexpr int kIcebound = static_cast<int>(AbnormalStatusId::Icebound);
constexpr int kFrostbite = static_cast<int>(AbnormalStatusId::Frostbite), kSpeed = 4;
static_assert(kIcebound == 15);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "shield owner", {kMove, kBasic, kStrong, kBasic, kBasic}, 160, 100, kHp);
    const auto reserve = scenario::make_pet(2, "owner reserve", {kBasic, kBasic, kStrong, kBasic, kBasic}, 150, 100, kHp);
    // Same real attack records everywhere. Lead foe's attack stat lets 60 power
    // partially consume 600, then 150 power naturally break the remainder.
    const auto foe = scenario::make_pet(3, "red attacker", {kBasic, kBasic, kStrong, kBasic, kBasic}, 120, 500, kHp);
    const auto foreign = scenario::make_pet(4, "foreign shield holder", {kForeignShieldMove, kBasic, kStrong, kBasic, kBasic}, 100, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, foreign, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

using Shields = std::array<std::array<std::array<int, 4>, 6>, 2>;
Shields shields(const BattleContext& ctx) {
    Shields out{};
    for (int side : {kOwner, kFoe}) {
        for (int i = 0; i < 6; ++i) {
            const auto& bank = ctx.seerRobot[side].elfPets[i].shield_bank_;
            out[side][i] = {bank.count(), bank.total(), bank.quantity_of(kShieldSource), bank.quantity_of(kForeignSource)};
        }
    }
    return out;
}

auto watcher_metadata(const BattleContext& ctx) {
    std::vector<std::array<int, 10>> out;
    for (const auto& [id, w] : ctx.event_center_.watchers()) {
        out.push_back({id, static_cast<int>(w.type), w.owner, w.register_round, w.duration_rounds,
                       int(w.once), static_cast<int>(w.scope_), w.valid_id_, w.source_effect_id, int(w.clone_copyable)});
    }
    std::sort(out.begin(), out.end());
    return out;
}

struct AuditCheckpoint {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::uint64_t draws;
    Shields banks;
    std::vector<std::array<int, 10>> listeners;

    explicit AuditCheckpoint(const BattleContext& ctx)
        : base(ctx), timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()),
          banks(shields(ctx)), listeners(watcher_metadata(ctx)) {}

    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers, label << ": raw anomaly slots differ");
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
        CHECK(shields(ctx) == banks, label << ": exact active or benched source quantities differ");
        CHECK(watcher_metadata(ctx) == listeners, label << ": watcher handles or metadata differ");
    }
};

int check_watcher(const BattleContext& ctx, int cast_round) {
    const auto& watchers = ctx.event_center_.watchers();
    CHECK(watchers.size() == 1 && ctx.event_center_.watch_count(EventType::EVENT_SHIELD_BROKEN) == 1 &&
          ctx.event_center_.quiescent(), "there is exactly one real live shield-break watcher, with no pending events");
    const auto& [id, w] = *watchers.begin();
    CHECK(id > 0 && w.type == EventType::EVENT_SHIELD_BROKEN && w.owner == kOwner && w.register_round == cast_round &&
          w.duration_rounds == 0 && !w.once && w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 &&
          w.source_effect_id == 0 && w.fn && *w.fn && w.clone_copyable,
          "the original value-capture watcher keeps TEAM scope, once=false, permanent lifetime and legacy zero metadata");
    return id;
}

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[kMoveSlot];
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 100 && move.must_hit &&
          move.priority == 0 && move.pp == 5 && move.maxPP == 5 && move.carryEffects.empty(), "use the original full 24892 skill");
    const auto& raw = move.rawEffectRecords();
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.effectBranches().size() == 1 && raw.size() == 2 && hit.size() == 2,
          "the complete original cast has both clauses in one hit branch");
    const auto inspect = [&](std::size_t i, int id, std::vector<int> args) {
        const auto& e = hit[i].effect;
        CHECK(raw[i].effect_id == id && raw[i].args == args, "the original SQLite argument slice is retained for " << id);
        args.insert(args.begin(), {kOwner, kFoe});
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
              e.args.owned_int_args == args, "the complete native clause and selector order are preserved for " << id);
    };
    inspect(0, 43, {1});
    inspect(1, kEffect, {kShield, kFixed, kChance, kIcebound});
    CHECK(hit[0].registerState == State::BATTLE_FIRST_SKILL_EFFECT && hit[1].registerState == hit[0].registerState,
          "healing and shield keep their original skill-effect timing and assembled order");
    for (int side : {kOwner, kFoe}) {
        const auto& basic = pet(ctx, side).skills[kBasicSlot];
        const auto& strong = pet(ctx, side).skills[kStrongSlot];
        CHECK(basic.id == kBasic && basic.must_hit && basic.power == 60 && basic.effectBranches().empty() &&
              strong.id == kStrong && strong.must_hit && strong.power == 150 && strong.effectBranches().empty(),
              "red probes execute whole untouched effect-free moves");
    }
}

struct Roll {
    ChancePoint point;
    int outcome, modulo;
    bool operator==(const Roll&) const = default;
};

struct NaturalSamples final : ChanceResolver {
    const BattleContext& ctx;
    mutable std::optional<SbsRng> prior;
    std::vector<Roll> rolls;

    explicit NaturalSamples(const BattleContext& c) : ctx(c) {}
    static bool on_watcher(const ChancePoint& p) { return p.kind == ChanceSiteKind::NativeSkill && p.rule_id == kEffect; }
    bool should_enumerate(const ChancePoint& p) const override {
        if (on_watcher(p)) prior.emplace(ctx.rng());
        return false;
    }
    int choose(const ChancePoint&) override {
        CHECK(false, "the observer must never force this real RNG outcome");
        return 0;
    }
    void record_sample(const ChancePoint& p, int outcome) override {
        if (!on_watcher(p)) return;
        CHECK(prior && p.actor == kOwner && p.target == kFoe && p.round == ctx.roundCount && p.subsite_id == 0 &&
              p.draw == ChanceDraw::LegacyModulo && p.percent == kChance &&
              p.options == (std::vector<ChanceOption>{{1, 50}, {0, 50}}), "the callback uses the original native 50% gate");
        const int roll = prior->next() % 100; // Advance only the local observation copy.
        CHECK(outcome == int(roll < kChance) && prior->state() == ctx.rng().state() &&
              prior->draw_count() == ctx.rng().draw_count(), "this exact unforced sample consumed one live RNG draw");
        rolls.push_back({p, outcome, roll});
        prior.reset();
    }
};

void play(auto& fight, Action owner, int own_slot, Action foe, int foe_slot) {
    const auto& ctx = fight.context();
    const int round = ctx.roundCount;
    submit(fight, kOwner, owner, own_slot);
    submit(fight, kFoe, foe, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the normal legal decisions executed one round");
}

struct Strike {
    int raw = 0, absorbed = 0, fixed = 0, breaks = 0, anomaly_end = 0;
    std::vector<Roll> rolls;
    bool operator==(const Strike&) const = default;
};

Strike red(auto& fight, int actor, int slot, int source, bool retaliates) {
    auto& ctx = fight.context();
    const int target = 1 - actor, round = ctx.roundCount;
    const auto& bank = pet(ctx, target).shield_bank_;
    const int before = bank.quantity_of(source), pp = pet(ctx, actor).skills[slot].pp;
    CHECK(bank.total() == before && bank.count() == int(before > 0), "the tested defender has no other shield entries");
    const std::array hp{pet(ctx, kOwner).hp(), pet(ctx, kFoe).hp()};
    CHECK(!ctx.has_any_active_abnormal_status(kOwner) && !ctx.has_any_active_abnormal_status(kFoe),
          "this red probe starts clean so only the actual shield retaliation can apply any status");
    const auto from = ctx.tape_.samples().size();
    const auto rng_before = ctx.rng().draw_count();
    NaturalSamples observed(ctx);
    CHECK(!ctx.binary_chance_replay, "the passive observer does not replace another resolver");
    ctx.binary_chance_replay.emplace().weighted_resolver = &observed;
    play(fight, actor == kOwner ? Action::SelectSkill : Action::Skip, actor == kOwner ? slot : 0,
         actor == kFoe ? Action::SelectSkill : Action::Skip, actor == kFoe ? slot : 0);
    ctx.binary_chance_replay.reset();
    Strike out;
    out.raw = ctx.ws.raw_attack_damage[actor];
    out.absorbed = std::min(out.raw, before);
    CHECK(out.raw > 0 && pet(ctx, actor).skills[slot].pp == pp - 1, "that actual red attack hit and paid unchanged PP");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_HIT && e.actor == actor && e.target == target;
    }), 1, "an actual hit reached the selected target");
    CHECK_EQ(bank.quantity_of(source), before - out.absorbed, "the correct original shield source absorbed actual red");
    CHECK_EQ(bank.count(), before > out.absorbed ? 1 : 0, "the shield is physically gone only when red fully depletes it");
    int red_damage = 0, fixed_events = 0, applied = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SHIELD_BROKEN) {
                CHECK(e.actor == actor && e.target == target, "the real red break identifies the actual attacker and shield holder");
                ++out.breaks;
            }
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                e.actor == actor && e.target == target) red_damage += e.amount;
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == static_cast<int>(DamageKind::FIXED)) {
                CHECK(out.breaks == 1 && e.actor == -1 && e.target == kFoe,
                      "fixed_damage fires after the genuine break and is unattributed (actor -1) against the current foe");
                out.fixed += e.amount;
                ++fixed_events;
            }
            if (e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kIcebound) ++applied;
        }
    }
    CHECK_EQ(out.breaks, int(before > 0 && before == out.absorbed), "the genuine break event survived on the ordinary tape");
    CHECK_EQ(red_damage, out.raw - out.absorbed, "only unabsorbed ordinary red was applied to HP");
    CHECK_EQ(out.fixed, retaliates ? kFixed : 0,
             "1751_WATCHER_FIXED_RETALIATION: after the genuine shield break the copied watcher deals exactly 300 fixed damage");
    CHECK_EQ(fixed_events, int(retaliates), "there is exactly one fixed retaliation event when the legacy predicate allows it");
    for (int side : {kOwner, kFoe}) {
        CHECK_EQ(hp[side] - pet(ctx, side).hp(), (side == target ? red_damage : 0) + (side == kFoe ? out.fixed : 0),
                 "red and unattributed fixed damage reconcile actual current-pet HP separately");
    }
    if (retaliates) {
        const auto& landed = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
        CHECK(landed.valid && landed.actor == -1 && landed.amount == kFixed && landed.kind == static_cast<int>(DamageKind::FIXED),
              "the last-landed ledger, like the tape, keeps the original unattributed fixed damage");
    }
    out.rolls = std::move(observed.rolls);
    CHECK_EQ(out.rolls.size(), retaliates ? 1u : 0u, "only actual legacy retaliation consumes the 50% roll");
    CHECK_EQ(ctx.rng().draw_count() - rng_before, 1u + out.rolls.size(), "one genuine damage draw plus the actual watcher roll, if any");
    const bool ice = !out.rolls.empty() && out.rolls.front().outcome == 1;
    CHECK_EQ(applied, int(ice), "the actual naturally successful roll applies Icebound with caster attribution");
    out.anomaly_end = ctx.get_abnormal_status_end_round(kFoe, kIcebound);
    CHECK_EQ(out.anomaly_end, ice ? round + 1 : 0, "the legacy application has its original one-round raw timer");
    return out;
}

struct Setup {
    int handle, cast_round, remaining;
    bool operator==(const Setup&) const = default;
};

Setup prepare(Source& fight) {
    const auto& ctx = fight.context();
    check_carrier(ctx);
    CHECK(ctx.event_center_.watchers().empty(), "no test or fixture supplied a watcher");
    const auto wound = red(fight, kFoe, kBasicSlot, kShieldSource, false);
    const int missing = kHp - pet(ctx, kOwner).hp();
    CHECK(missing > 0 && missing == wound.raw, "the owner was actually pre-wounded by legal red before casting");
    const int cast_round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    play(fight, Action::SelectSkill, kMoveSlot, Action::Skip, 0);
    CHECK(pet(ctx, kOwner).skills[kMoveSlot].pp == 4 && pet(ctx, kOwner).hp() == kHp &&
          ctx.ws.last_heal_amount[kOwner] == missing, "the original 43 coeffect completely healed the real wound and used one PP");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == missing;
    }), 1, "real 43 restoration reached the tape during the cast");
    CHECK(pet(ctx, kOwner).shield_bank_.total() == kShield && pet(ctx, kOwner).shield_bank_.quantity_of(kShieldSource) == kShield,
          "1751 granted the literal 600-point source-175100 shield");
    const int handle = check_watcher(ctx, cast_round);
    const auto chip = red(fight, kFoe, kBasicSlot, kShieldSource, false);
    const int remaining = pet(ctx, kOwner).shield_bank_.quantity_of(kShieldSource);
    CHECK(remaining > 0 && remaining < kShield && remaining == kShield - chip.raw && pet(ctx, kOwner).hp() == kHp &&
          check_watcher(ctx, cast_round) == handle, "park with a genuine unbroken, partially depleted source shield and live watcher");
    std::cout << "[1751] real wound/heal=" << missing << " chip=" << chip.raw << " source=" << kShieldSource
              << " remaining=" << remaining << " watcher=" << handle << std::endl;
    return {handle, cast_round, remaining};
}

void describe(std::string_view label, const Strike& strike) {
    std::cout << "[1751] " << label << ": red=" << strike.raw << " absorbed=" << strike.absorbed
              << " breaks=" << strike.breaks << " fixed=" << strike.fixed << " roll=";
    if (strike.rolls.empty()) std::cout << "none";
    else std::cout << strike.rolls.front().modulo << "->" << strike.rolls.front().outcome;
    std::cout << " Icebound end=" << strike.anomaly_end << std::endl;
}

void foreign_shield(auto& fight, bool switch_owner) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kFoe).skills[0];
    const int pp = move.pp;
    play(fight, switch_owner ? Action::ChoosePet : Action::Skip, switch_owner ? kReserve : 0, Action::SelectSkill, 0);
    CHECK(move.id == kForeignShieldMove && move.pp == pp - 1 &&
          pet(ctx, kFoe).shield_bank_.quantity_of(kForeignSource) == kForeignShield,
          "the real foreign 20059 created only the source-49 shield, not another watcher");
}

void alternate_target(auto& fight, const Setup& setup) {
    const auto& ctx = fight.context();
    play(fight, Action::Skip, 0, Action::ChoosePet, kReserve);
    CHECK_EQ(ctx.on_stage[kFoe], kReserve, "genuine opponent switch puts a different shield holder on stage");
    check_native(pet(ctx, kFoe).skills[0], kForeignSource, {kForeignShield});
    foreign_shield(fight, false);
    describe("foreign break while caster still holds its shield", red(fight, kOwner, kStrongSlot, kForeignSource, false));
    CHECK(pet(ctx, kOwner).shield_bank_.quantity_of(kShieldSource) == setup.remaining && check_watcher(ctx, setup.cast_round) == setup.handle,
          "an unrelated break is ignored while the current caster still has its source shield");

    foreign_shield(fight, true);
    const auto& benched = ctx.seerRobot[kOwner].elfPets[kLead];
    CHECK(ctx.on_stage[kOwner] == kReserve && pet(ctx, kOwner).shield_bank_.empty() &&
          benched.shield_bank_.quantity_of(kShieldSource) == setup.remaining && check_watcher(ctx, setup.cast_round) == setup.handle,
          "actually switching keeps the real partial shield on the benched original and the TEAM watcher on the side");
    const auto during_switch = red(fight, kOwner, kStrongSlot, kForeignSource, true);
    CHECK(during_switch.breaks == 1 && check_watcher(ctx, setup.cast_round) == setup.handle &&
          benched.shield_bank_.quantity_of(kShieldSource) == setup.remaining,
          "legacy behavior: a foreign shield break now retaliates without consuming the benched source or TEAM listener");
    describe("foreign break after switching both leads", during_switch);
}

void settle(auto& fight, bool ice, const Setup& setup) {
    const auto& ctx = fight.context();
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx, kFoe).hp();
    play(fight, Action::Skip, 0, Action::Skip, 0);
    CHECK_EQ(pet(ctx, kFoe).hp(), hp, "a new round without a break cannot cause more retaliation");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) { return e.type == EventType::EVENT_SHIELD_BROKEN; }),
             0, "no synthetic shield event was injected to exercise the watcher");
    CHECK(check_watcher(ctx, setup.cast_round) == setup.handle && ctx.get_abnormal_status_end_round(kFoe, kIcebound) == 0,
          "the original non-once TEAM listener survives actual Icebound cleanup");
    CHECK(ctx.has_active_abnormal_status(kFoe, kFrostbite) == ice && ctx.ability_level(kFoe, kSpeed) == (ice ? -1 : 0),
          "on an actual successful branch Icebound naturally becomes Frostbite and drops Speed; the failed branch does not");
}

void test_seed(unsigned seed, bool win) {
    std::cout << "[1751] seed=" << seed << std::endl;
    const auto teams = fixture();
    Source mother(teams, seed), direct(teams, seed);
    const Setup setup = prepare(mother), control = prepare(direct);
    CHECK(setup == control, "independent same-seed setup kept the same true partial shield and watcher handle");
    const auto& root = mother.context();
    const AuditCheckpoint parked(root);
    parked.matches(direct.context(), "both independently played partial-shield decisions");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    for (const auto* branch : {&replay, &other}) {
        CHECK(check_watcher(*branch, setup.cast_round) == setup.handle &&
              branch->event_center_.watchers().at(setup.handle).fn == root.event_center_.watchers().at(setup.handle).fn &&
              pet(*branch, kOwner).shield_bank_.quantity_of(kShieldSource) == setup.remaining,
              "admission keeps the same real watcher handle, immutable value callback and partial source shield");
        parked.matches(*branch, "admitted clone preserved the original shield, watcher, RNG and tape checkpoint");
    }
    std::cout << "[1751] clone admission: round=" << replay.roundCount << " TEAM watcher=" << setup.handle
              << " once=false remaining=" << setup.remaining << std::endl;

    alternate_target(*sibling, setup);
    parked.matches(root, "alternate on-stage holders leave the mother unchanged");
    parked.matches(replay, "alternate on-stage holders leave the true source replay unchanged");
    parked.matches(direct.context(), "alternate on-stage holders do not alter straight play");
    const AuditCheckpoint branched(other);
    const auto straight = red(direct, kFoe, kStrongSlot, kShieldSource, true);
    parked.matches(replay, "straight break cannot advance the still-parked replay");
    const auto broken = red(*fork, kFoe, kStrongSlot, kShieldSource, true);
    CHECK(broken == straight && broken.breaks == 1 && pet(replay, kOwner).shield_bank_.empty() &&
          (broken.rolls.front().outcome != 0) == win && check_watcher(replay, setup.cast_round) == setup.handle,
          "both real source breaks agree on red, fixed, unforced anomaly outcome and retained listener");
    describe("real source break", broken);
    AuditCheckpoint(direct.context()).matches(replay, "same-seed material HP, PP, stages, source banks, timers, watcher, RNG and tape");
    parked.matches(root, "real break did not consume the mother's shield or listener");
    branched.matches(other, "real break did not advance the switched sibling");

    settle(*fork, win, setup);
    settle(direct, win, setup);
    AuditCheckpoint(direct.context()).matches(replay, "same-seed post-break cleanup while the permanent watcher remains");
    parked.matches(root, "following cleanup did not affect the original");
    branched.matches(other, "following cleanup did not affect the alternate target");
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_seed(1234u, true);
    test_seed(1236u, false);
}
