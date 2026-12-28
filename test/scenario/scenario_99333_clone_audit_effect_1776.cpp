// DB 35736: complete physical HIT [494; 1776:2]. 1776 transfers a real positive stage
// and issues the existing defender-bound kFullNull attack COUNT ticket, not a round window.
// 20052 raises the foe's Defense, 10017 is a natural 90%-accuracy attack with a native
// self-drop on hit, and 20004 is a native attribute hit with a real opponent drop.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1776;
constexpr int kCarrier = 35736, kBoost = 20052, kAttack = 10017, kAttr = 20004, kBasic = 10037;
constexpr int kDefense = int(NumericalPropertyIndex::DEFENSE), kAttrStat = 1;
constexpr int kFullNull = int(HitInvalidMode::kFullNull);
constexpr unsigned kSeed = 11, kCarrierMissSeed = 71;

std::array<SeerRobot, 2> fixture(int carrier = kCarrier) {
    const auto owner = scenario::make_pet(1,"native caster",{carrier,kBasic,kBasic,kBasic,kBasic},240,220,12000);
    const auto foe = scenario::make_pet(2,"native boost and probes",{kBoost,kAttack,kAttr,kBasic,kBasic},140,210,13000);
    const auto owner_reserve = scenario::make_pet(3,"unprotected replacement",{kBasic,kBasic,kBasic,kBasic,kBasic},190,220,11500);
    const auto foe_reserve = scenario::make_pet(4,"replacement attacker",{kBoost,kAttack,kAttr,kBasic,kBasic},160,210,12500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,owner_reserve,empty,empty,empty,empty}),
            SeerRobot({foe,foe_reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
auto cursor(const SbsRng& r) { return std::pair{r.state(),r.draw_count()}; }

void assembly(const BattleContext& ctx) {
    const auto& m = pet(ctx,kOwner).skills[0];
    CHECK(m.id == kCarrier && m.type == SkillType::Physical && m.power == 85 && m.accuracy == 97 && !m.must_hit &&
          m.priority == 3 && m.maxPP == 20 && m.critical_strike_rate == 0 && m.carryEffects.empty() &&
          m.arg_overrides_.empty() && m.disabled_.empty(),"complete unaltered 35736: native flags, +3, 20 PP, no overrides");
    const auto& branches = m.effectBranches();
    const auto& hit = branches.at(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit.size() == 2 && hit[0].effect.id == 494 && hit[1].effect.id == kEffect,
          "native HIT order [494,1776], neither node removed, substituted, or sliced");
    for (const auto& n : hit) {
        CHECK(EffectFactory::is_clone_audited(n.effect) && !Skills::is_parsed_unit_effect(n.effect) &&
              !n.effect.args.extra,"both full carrier nodes execute their audited native registry functions");
    }
    CHECK(hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe}) &&
          hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,2}),"original native DB payloads");
}

void tickets(const BattleContext& ctx, int counts) {
    int actual = 0;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != kEffect) continue;
        ++actual;
        CHECK(t.category == RuleCategory::HIT_INVALID_ATTACK && t.subtype == kFullNull &&
              t.source_owner == kOwner && t.target == kOwner && t.source_slot == -1 && t.scope == EffectScope::ON_STAGE &&
              t.remaining_counts == counts && t.remaining_rounds == 0 && !t.is_round_type(),
              "1776 copies the real defender-bound kFullNull count ticket, never a time window");
    }
    CHECK(actual == int(counts > 0) && ctx.rule_center_.hit_invalid_remaining(kOwner,0) == counts &&
          ctx.rule_center_.hit_invalid_remaining(kOwner,1) == 0 && ctx.rule_center_.hit_invalid_remaining(kFoe) == 0 &&
          !ctx.has_round_effects(kOwner) && !ctx.rule_center_.is_attack_nullified(kFoe,ctx.roundCount),
          "only the attack-specific ON_STAGE count materializes; no round effect, ATTACK_NULLIFY or attribute ticket");
    const Checkpoint snapshot(ctx);
    int displayed = 0;
    for (const auto& t : snapshot.state.at("ruleTickets")) {
        if (t.at("sourceEffectId") != kEffect) continue;
        ++displayed;
        CHECK(t.at("category") == int(RuleCategory::HIT_INVALID_ATTACK) && t.at("subtype") == kFullNull &&
              t.at("counts") == counts && t.at("rounds") == 0 && !t.at("expired").get<bool>(),
              "full-state exposes the genuine source ID, subtype and remaining count without expiry");
    }
    CHECK_EQ(displayed,actual,"physical removal and full-state visibility agree");
}

struct Exact {
    Checkpoint full;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : full(ctx),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx, const char* why) const {
        full.matches(ctx,why);
        CHECK(rng == cursor(ctx),why << ": exact RNG position and draw count");
    }
};

struct Events {
    int used = 0, hit = 0, invalid = 0, stolen = 0;
    std::vector<int> red;
    std::vector<std::pair<int,int>> stages;
};
Events evidence(const BattleContext& ctx, std::size_t begin, int side, const Skills& skill, int stage) {
    Events out;
    count_events(ctx,begin,[&](const BattleEvent& e) {
        if (e.type == EventType::EVENT_SKILL_USED && e.actor == side) {
            CHECK(e.skill_id == skill.id && e.used_attribute == (skill.type == SkillType::Attribute),"actual use keeps original skill ID/type");
            ++out.used;
        }
        if (e.type == EventType::EVENT_HIT && e.actor == side) ++out.hit;
        if (e.type == EventType::EVENT_SKILL_INVALID && e.actor == side) ++out.invalid;
        if (e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.actor == side && e.target == 1-side && e.stat_loss_kind == 1) out.stolen += e.amount;
        if (e.type == EventType::EVENT_STAT_CHANGED && e.stat_index == stage) out.stages.emplace_back(e.target,e.level_delta);
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == side && e.target == 1-side &&
            e.damage_kind == int(DamageKind::NORMAL)) out.red.push_back(e.amount);
        return false;
    });
    return out;
}

void prepare(Source& game, bool boosted) {
    const auto& ctx = game.context();
    const auto& m = pet(ctx,kFoe).skills[0];
    check_native(m,4,{kDefense,100,2});
    CHECK(m.id == kBoost && m.type == SkillType::Attribute && m.must_hit && m.accuracy == 100 && m.maxPP == 20,
          "real 20052 with native guaranteed flags");
    const auto before = cursor(ctx);
    const auto begin = ctx.tape_.samples().size();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,boosted ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    const auto ev = evidence(ctx,begin,kFoe,m,kDefense);
    CHECK(ev.hit == int(boosted) && ev.stages == (boosted ? std::vector{std::pair{kFoe,2}} : decltype(ev.stages){}) &&
          m.pp == m.maxPP-int(boosted) && ctx.ability_levels[kFoe][kDefense] == 2*int(boosted) &&
          ctx.ability_levels[kOwner][kDefense] == 0 && cursor(ctx) == before,"the setup is a real HIT and stat change, or an actual empty control");
    tickets(ctx,0);
}

int cast(auto& game, bool boosted, bool miss) {
    const auto& ctx = game.context();
    assembly(ctx);
    const auto& m = pet(ctx,kOwner).skills[0];
    const int pp = m.pp, hp = pet(ctx,kFoe).hp();
    CHECK(ctx.ability_levels[kFoe][kDefense] == 2*int(boosted),"actual pre-cast target defense");
    const auto begin = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int roll = witness.next()%100;
    CHECK((roll >= m.accuracy) == miss,"unaltered 97% natural hit/miss roll");
    if (!miss) witness.next(); // ordinary damage variation
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const auto ev = evidence(ctx,begin,kOwner,m,kDefense);
    const bool stolen = boosted && !miss;
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(m.pp == pp-1 && ev.used == 1 && ev.hit == int(!miss) && ev.invalid == int(miss) &&
          (red > 0) == !miss && pet(ctx,kFoe).hp() == hp-red && ev.red == (miss ? std::vector<int>{} : std::vector{red}) &&
          cursor(ctx) == cursor(witness) && ctx.effect_arg_faults.empty(),"native 35736 pays PP and reports the real hit or miss and red damage");
    CHECK(ev.stolen == int(stolen) && ev.stages == (stolen ? std::vector{std::pair{kFoe,-2},std::pair{kOwner,2}} : decltype(ev.stages){}) &&
          ctx.ability_levels[kOwner][kDefense] == 2*int(stolen) && ctx.ability_levels[kFoe][kDefense] == 2*int(boosted && miss),
          "1776 transfers positive levels to the caster, not merely clearing or creating them; neither empty nor miss transfers");
    CHECK(!ctx.ws.boost_pierced[kFoe],"494's original hit-only flag does not linger at the next decision");
    tickets(ctx,2*int(stolen));
    std::cout << "[99333] cast roll=" << roll << " red=" << red << " foe/owner Defense=" << ctx.ability_levels[kFoe][kDefense]
              << '/' << ctx.ability_levels[kOwner][kDefense] << " 1776=" << 2*int(stolen) << std::endl;
    return red;
}

enum class Probe { Null, Normal, NaturalMiss, Attribute };
int probe(auto& game, Probe path, int remaining) {
    const auto& ctx = game.context();
    const bool attr = path == Probe::Attribute, miss = path == Probe::NaturalMiss, nulled = path == Probe::Null;
    const int slot = attr ? 2 : 1;
    const auto& m = pet(ctx,kFoe).skills[slot];
    if (attr) check_native(m,5,{kAttrStat,100,-1}); else check_native(m,4,{kDefense,100,-1});
    CHECK(m.id == (attr ? kAttr : kAttack) && m.type == (attr ? SkillType::Attribute : SkillType::Special) &&
          !m.must_hit && m.priority == 0 && m.accuracy == (attr ? 100 : 90) && m.maxPP == (attr ? 30 : 5),
          "probe retains unaltered native hit flags and finite PP");
    const int pp = m.pp, hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp();
    const int stage = attr ? kAttrStat : kDefense, changed_side = attr ? kOwner : kFoe;
    const int prior = ctx.ability_levels[changed_side][stage];
    const auto begin = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int roll = witness.next()%100;
    CHECK((roll >= m.accuracy) == miss,"incoming skill uses its own actual accuracy, not a forced result");
    if (!attr && !miss) witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    const auto ev = evidence(ctx,begin,kFoe,m,stage);
    const int damage = hp-pet(ctx,kOwner).hp(), raw = ctx.ws.raw_attack_damage[kFoe];
    const int change = ctx.ability_levels[changed_side][stage]-prior;
    std::cout << "[99333] probe move=" << m.id << " roll=" << roll << " raw=" << raw << " HP debit=" << damage
              << " HIT/INVALID=" << ev.hit << '/' << ev.invalid << " ws null=" << ctx.ws.hit_invalid_detected[kFoe] << '/'
              << ctx.ws.hit_invalid_mode[kFoe] << '/' << ctx.ws.hit_invalid_zero_damage[kFoe] << " stage delta=" << change
              << " 1776=" << ctx.rule_center_.hit_invalid_remaining(kOwner,0) << std::endl;
    // This behavioral assertion, not clone admission or raw ticket count, must go red in MUT.
    if (nulled) CHECK(damage == 0 && change == 0 && raw > 0 && ev.hit == 1 && ev.invalid == 0 && ev.red.empty() &&
                      ctx.ws.hit_invalid_detected[kFoe] && ctx.ws.hit_invalid_mode[kFoe] == kFullNull &&
                      ctx.ws.hit_invalid_zero_damage[kFoe],"1776 clone behavior: landed attack must lose both real red damage and its native HIT effect (kFullNull)");
    CHECK(ev.used == 1 && ev.hit == int(!miss) && ev.invalid == int(miss) && m.pp == pp-1 &&
          cursor(ctx) == cursor(witness) && ctx.effect_arg_faults.empty() && pet(ctx,kFoe).hp() == foe_hp,
          "real input, actual outcome events, PP and exact RNG; no secondary damage to attacker");
    if (!nulled) CHECK(!ctx.ws.hit_invalid_detected[kFoe] && !ctx.ws.hit_invalid_zero_damage[kFoe],"normal, attribute and natural miss are not HIT_INVALID");
    const bool drop = attr || path == Probe::Normal;
    CHECK(change == -int(drop) && ev.stages == (drop ? std::vector{std::pair{changed_side,-1}} : decltype(ev.stages){}),
          "native hit clause is visible exactly on normal and attribute hits");
    CHECK(path == Probe::Normal ? (raw > 0 && damage == raw && ev.red == std::vector{damage}) : (damage == 0 && ev.red.empty()),
          "actual HP and damage events agree, not just a workspace flag");
    tickets(ctx,remaining);
    return damage;
}

void replay() {
    Source source(fixture(),kSeed), direct(fixture(),kSeed), empty(fixture(),kSeed);
    prepare(source,true);
    prepare(direct,true);
    prepare(empty,false);
    const auto& root = source.context();
    const Exact before(root);
    auto early = source.clone();
    before.matches(early->context(),"genuine pre-cast clone carries the live boost and whole move");
    const int armed_red = cast(*early,true,false);
    before.matches(root,"playing the pre-cast clone does not change its source");
    CHECK(cast(empty,false,false) == armed_red,"same-seed complete 35736 red stays native in empty control");
    CHECK(cast(source,true,false) == armed_red && cast(direct,true,false) == armed_red,"same-seed independent FSM agrees with pre-cast clone");
    const Exact armed(root);
    armed.matches(early->context(),"pre-cast fork independently reaches the same live ticket");
    armed.matches(direct.context(),"the independent FSM is at the same armed decision");
    auto fork = source.clone();
    auto switch_owner = source.clone();
    auto switch_foe = source.clone();
    auto& copied = fork->context();
    armed.matches(copied,"post-cast clone, live count, PP, HP, stages, events and RNG");
    tickets(copied,2);
    // MUT anchor: only the materialized 1776 ticket in 'copied' is removed.
    probe(*fork,Probe::Null,1);
    probe(direct,Probe::Null,1);
    Exact(direct.context()).matches(copied,"first real attack spends one count, not a round");
    CHECK(probe(empty,Probe::Normal,0) > 0,"same seed and real 10017 in empty control does red damage and runs its self-drop");
    armed.matches(switch_owner->context(),"first attack in fork leaves the untouched sibling armed");
    armed.matches(switch_foe->context(),"opposite switch sibling also remains independent");

    submit(*fork,kOwner,Action::Skip);
    submit(*fork,kFoe,Action::Skip);
    submit(direct,kOwner,Action::Skip);
    submit(direct,kFoe,Action::Skip);
    fresh_decision(copied);
    tickets(copied,1);
    for (const auto& [path,remain] : {std::pair{Probe::Attribute,1},std::pair{Probe::NaturalMiss,1},
                                     std::pair{Probe::Null,0},std::pair{Probe::Normal,0}}) {
        const Exact prior(direct.context());
        const auto damage = probe(*fork,path,remain);
        prior.matches(direct.context(),"advancing a fork never advances independent direct play");
        CHECK_EQ(probe(direct,path,remain),damage,"independent same-seed damage result");
        Exact(direct.context()).matches(copied,"independent continuations agree through attribute hit, true attack miss and exhaustion");
        armed.matches(root,"playing the fork does not spend or age the source's ticket");
    }

    for (auto* branch : {switch_owner.get(),switch_foe.get()}) {
        const int side = branch == switch_owner.get() ? kOwner : kFoe;
        const auto& ctx = branch->context();
        const int hp = pet(ctx,side).hp();
        submit(*branch,side,Action::ChoosePet,1);
        submit(*branch,1-side,Action::Skip);
        fresh_decision(ctx);
        CHECK(ctx.on_stage[side] == 1 && ctx.on_stage[1-side] == 0 &&
              ctx.seerRobot[side].elfPets[0].hp() == hp,"proper native switch leaves original pet parked and intact");
        tickets(ctx,side == kOwner ? 0 : 2);
        probe(*branch,side == kOwner ? Probe::Normal : Probe::Null,side == kOwner ? 0 : 1);
        CHECK_EQ(ctx.seerRobot[side].elfPets[0].hp(),hp,"only the replacement is active for the real hit");
        armed.matches(root,"switch branch cannot clear or consume source ticket");
        Exact(direct.context()).matches(copied,"switch branch cannot affect exhausted fork");
    }
}

void carrier_miss() {
    Source source(fixture(),kCarrierMissSeed), direct(fixture(),kCarrierMissSeed);
    prepare(source,true);
    prepare(direct,true);
    const Exact before(source.context());
    auto branch = source.clone();
    CHECK(cast(*branch,true,true) == 0 && cast(direct,true,true) == 0,"97 boundary miss is genuine, even with positive enemy Defense");
    Exact(direct.context()).matches(branch->context(),"independent same-seed natural carrier miss");
    std::string error;
    auto after_miss = branch->clone(error);
    CHECK(after_miss,"the miss decision must admit a second real clone: " << error);
    tickets(after_miss->context(),0);
    CHECK(cast(*after_miss,true,false) == cast(direct,true,false),"the next natural hit can still transfer the preserved +2");
    Exact(direct.context()).matches(after_miss->context(),"independent recovery after the real miss");
    before.matches(source.context(),"neither miss nor recovery advances the armed-roster source");
}
// Separate evidence mode: the historical 905 carrier's unaudited 1381 must not be
// dropped just to force clone admission. Its real 1776 still works in the live FSM.
void legacy_35842() {
    constexpr int kLegacy = 35842;
    Source game(fixture(kLegacy),kSeed);
    prepare(game,true);
    auto& ctx = game.context();
    const auto& m = pet(ctx,kOwner).skills[0];
    const auto& hit = m.effectBranches().at(SkillExecResult::HIT);
    CHECK(m.id == kLegacy && m.type == SkillType::Special && m.power == 85 && m.must_hit && m.accuracy == 96 &&
          m.priority == 3 && m.maxPP == 20 && m.effectBranches().size() == 1 && hit.size() == 2 &&
          hit[0].effect.id == 1381 && hit[1].effect.id == kEffect &&
          hit[0].effect.logic && !Skills::is_parsed_unit_effect(hit[0].effect) && !EffectFactory::is_clone_audited(hit[0].effect) &&
          EffectFactory::is_clone_audited(hit[1].effect) &&
          hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,2}) &&
          hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,2}),"full historical 35842, with native 1381 still present and unaudited");
    const auto begin = ctx.tape_.samples().size();
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const auto ev = evidence(ctx,begin,kOwner,m,kDefense);
    CHECK(ev.hit == 1 && ev.stolen == 1 && m.pp == 19,"unaltered legacy carrier still transfers the real boost in native play");
    tickets(ctx,2);
    const Exact before(ctx);
    std::string error;
    {
        std::lock_guard lock(ctx.run_mutex);
        auto denied = BattleClone::owned_at_decision(ctx,error);
        CHECK(!denied && error.find("skill 35842 has an unverified branch effect") != std::string::npos,error);
    }
    before.matches(ctx,"legacy refusal does not alter live gameplay");
    std::cout << "[legacy 35842] native transfer and 1776 count=2; 1381 unaudited; actual clone admission: " << error << std::endl;
}
} // namespace

int main(int argc, char** argv) {
    clone_audit::load_data(argv);
    if (argc == 2 && std::string_view(argv[1]) == "--legacy-35842") {
        legacy_35842();
        return 0;
    }
    replay();
    carrier_miss();
}
