// Effect 1531: original 27020 [1440,936,1531,843] and genuine 21509 [170:8].
// Observe the original skill-effect slots: ordinary fixed damage, or equal true
// damage if the first mover's real 170 ward has already been granted.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 27020, kBasic = 10037, kWard = 21509, kHood = 27331;
constexpr int kTick = 1531, kPink = 300, kRounds = 3, kFatigue = 7, kMax = 8000;
constexpr unsigned kSeed = 1234u;
constexpr State kFirst = State::BATTLE_FIRST_SKILL_EFFECT, kSecond = State::BATTLE_SECOND_SKILL_EFFECT;

std::array<SeerRobot,2> fixture(bool hood = false) {
    const auto owner = scenario::make_pet(1,"window caster",{kMove,kBasic,kBasic,kBasic,kBasic},120,150,kMax);
    const auto reserve = scenario::make_pet(2,"caster reserve",{kMove,kBasic,kBasic,kBasic,kBasic},120,150,kMax);
    const auto lead = scenario::make_pet(3,"ward lead",{hood ? kHood : kBasic,kWard,kBasic,kBasic,kBasic},260,150,kMax);
    const auto guard = scenario::make_pet(4,"ward reserve",{kBasic,kWard,kBasic,kBasic,kBasic},260,150,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({lead,guard,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
auto pink(const BattleContext& ctx) {
    const auto& p = ctx.resolvedPink;
    return std::tuple{p.actor,p.target,p.tier,p.raw,p.final,p.absorbed,p.true_damage,p.to_hood};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    decltype(pink(std::declval<const BattleContext&>())) last_pink;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)),last_pink(pink(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx) && last_pink == pink(ctx),
              label << ": exact timers, RNG draws and pink snapshot");
    }
};

const Effect& carrier(const Skills& skill) {
    const auto& hit = skill.effectBranches().at(SkillExecResult::HIT);
    std::cout << "27020 carrier: hit=" << skill.must_hit << " accuracy=" << skill.accuracy << " priority=" << skill.priority
              << " maxPP=" << skill.maxPP << " clauses=" << hit.size() << std::endl;
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 && skill.must_hit &&
              skill.accuracy == 95 && skill.priority == 0 && skill.pp == 5 && skill.maxPP == 5 &&
              skill.carryEffects.empty() && hit.size() == 4,"complete original 27020 retains its hit flags, priority and finite PP");
    const std::array ids{1440,936,kTick,843};
    const std::array<std::vector<int>,4> args{{{kOwner,kFoe,2},{kOwner,kFoe,100,kFatigue,2},
                                              {kOwner,kFoe,kRounds,kPink,0},{kOwner,kFoe,2,2}}};
    for (std::size_t i = 0; i < hit.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && !e.args.extra && e.args.vec_count == 0 &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e),
              "all four co-loaded clauses retain the original order, audited identities and full argument slices");
    }
    return hit[2].effect;
}

void nodes(const BattleContext& ctx,int start,bool live) {
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[2].effect;
    int count = 0, active = 0;
    for (const auto& [timing,sides] : ctx.skills_effects.all()) {
        for (const auto& [key,node] : sides[kOwner]) {
            if (node.source_id_ != kTick) continue;
            ++count;
            const auto& e = *node.getEffect();
            CHECK((timing == kFirst || timing == kSecond) && node.getTriggerState() == timing && node.owner() == kOwner &&
                      node.scope_ == EffectScope::ON_STAGE && node.getRegisteredRound() == start &&
                      node.getDurationRounds() == kRounds && !node.once_,"the original two ON_STAGE slots and three-round lifetime survive");
            CHECK((e.id == kTick && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
                   e.args.owned_int_args == std::vector{kOwner,kFoe,kPink} && e.args.owned_vec_offsets == std::vector{0} &&
                   e.args.owned_vec_sizes == std::vector{3} && e.args.int_args == e.args.owned_int_args.data() &&
                   e.args.vec_offsets == e.args.owned_vec_offsets.data() && e.args.vec_sizes == e.args.owned_vec_sizes.data()),
                  "each true tick owns three ints and its slice, with the same audited function identity as the cast");
            active += node.valid_id_ == ctx.round_effect_valid_id[kOwner] && ctx.roundCount >= start && ctx.roundCount < start+kRounds;
        }
    }
    CHECK_EQ(active,live ? 2 : 0,"live physical nodes match the original window and on-stage epoch");
    if (live) {
        CHECK_EQ(count,2,"exactly two original tick slots are resident");
        const auto full = nlohmann::json::parse(ctx.getFullStateJson());
        for (const State timing : {kFirst,kSecond}) {
            const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
            const auto& displayed = full.at("skillEffects").at(key).at("effects");
            CHECK_EQ(std::ranges::count_if(displayed,[&](const auto& e) {
                return e.at("effectId") == kTick && e.at("sourceId") == kTick && e.at("scope") == 0 &&
                       e.at("duration") == kRounds && e.at("registeredRound") == start &&
                       !e.at("isExpired").template get<bool>() && !e.at("invalidated").template get<bool>() &&
                       e.at("args") == nlohmann::json::array({kOwner,kFoe,kPink});
            }),1,"full-state displays each real live 1531 slot with its original payload and scope");
        }
    }
}

void turn(auto& game,Action own,int os,Action foe,int fs) {
    const auto& ctx = game.context();
    const auto round = ctx.roundCount;
    submit(game,kOwner,own,os);
    submit(game,kFoe,foe,fs);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"legal original actions reach the next decision");
}

int opening(Source& game) {
    const auto& ctx = game.context();
    const auto& sk = pet(ctx,kOwner).skills[0];
    carrier(sk);
    const int round = ctx.roundCount, before = sk.pp, hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,0,Action::SelectSkill,0);
    std::cout << "opening: round=" << round << " next=" << ctx.roundCount << " second=" << ctx.is_second_mover(kOwner)
              << " pp=" << sk.pp << " fatigue=" << ctx.has_active_abnormal_status(kFoe,kFatigue) << " raw=" << ctx.resolvedPink.raw
              << " draws=" << ctx.rng().draw_count() << std::endl;
    CHECK(ctx.is_second_mover(kOwner) && sk.pp == before-1 && pet(ctx,kFoe).hp() == hp-kPink &&
              ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT,
          "full 27020 hits, pays PP and already ticks in its real casting slot (legacy behavior)");
    const auto& r = ctx.resolvedPink;
    CHECK(r.actor == kOwner && r.target == kFoe && r.tier == PinkDamageTier::FIXED &&
              r.raw == kPink && r.final == kPink && r.absorbed == 0,
          "legacy casting-slot tick runs even though the stored lifetime starts next round");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.state == static_cast<int>(kSecond) && e.damage_kind == static_cast<int>(DamageKind::FIXED) && e.amount == kPink;
    }),1,"casting-slot damage belongs to the original fixed path");
    CHECK(ctx.has_active_abnormal_status(kFoe,kFatigue),"936 really inflicts its original fatigue through the full carrier");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kFatigue;
    }),1,"936 genuine fatigue event is separate from the fixed/true tick");
    CHECK(ctx.is_immune(kOwner,ImmunityType::ANOMALY,kFirst,kFatigue),"1440's original anomaly ward is live at the decision");
    nodes(ctx,round+1,true);
    return round+1;
}

void damage(auto& game,Action foe,int slot,bool first,bool live,bool immune) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const auto& selected = pet(ctx,kOwner).skills[1];
    const auto& target = foe == Action::ChoosePet ? ctx.seerRobot[kFoe].elfPets[slot] : pet(ctx,kFoe);
    const auto& ward = target.skills[1];
    check_native(ward,170,{8});
    CHECK(ward.id == kWard && ward.must_hit && ward.type == SkillType::Attribute && ward.accuracy == 100 &&
              ward.priority == 0 && ward.maxPP == 10 && ward.carryEffects.empty(),"21509 itself is the full audited first-only ward");
    const int pp = selected.pp, ward_pp = ward.pp, hp = target.hp(), round = ctx.roundCount;
    turn(game,Action::SelectSkill,1,foe,slot);
    const auto& r = ctx.resolvedPink;
    const int state = static_cast<int>(first ? kFirst : kSecond);
    const auto events = [&](EventType type,DamageKind kind,int amount) {
        return count_events(ctx,from,[&](const auto& e) {
            return e.type == type && e.actor == kOwner && e.target == kFoe && e.state == state &&
                   e.damage_kind == static_cast<int>(kind) && e.amount == amount;
        });
    };
    std::cout << "1531 round=" << round << " first=" << !ctx.is_second_mover(kOwner)
              << " raw/final/absorbed=" << r.raw << '/' << r.final << '/' << r.absorbed
              << " fixed=" << events(EventType::EVENT_TAKE_DAMAGE,DamageKind::FIXED,kPink)
              << " immune=" << events(EventType::EVENT_DAMAGE_IMMUNED,DamageKind::FIXED,kPink)
              << " true=" << events(EventType::EVENT_TAKE_DAMAGE,DamageKind::TRUE_DMG,kPink)
              << " red=" << ctx.ws.raw_attack_damage[kOwner] << " heal=" << ctx.ws.last_heal_amount[kFoe]
              << " HP loss=" << hp-target.hp() << " draws=" << ctx.rng().draw_count() << std::endl;
    CHECK(ctx.is_second_mover(kOwner) != first && selected.pp == pp-1 && ward.pp == ward_pp-int(foe == Action::SelectSkill),
          "genuine move order and ordinary PP charges are retained");
    if (immune) {
        CHECK(events(EventType::EVENT_DAMAGE_IMMUNED,DamageKind::FIXED,kPink) == 1 &&
                  events(EventType::EVENT_TAKE_DAMAGE,DamageKind::TRUE_DMG,kPink) == 1,
              "1531_LIVE_TRUE_TICK: copied SECOND_SKILL_EFFECT must emit both blocked fixed and equal true damage");
    }
    if (live) {
        CHECK(r.actor == kOwner && r.target == kFoe && r.tier == PinkDamageTier::FIXED && r.raw == kPink &&
                  r.final == (immune ? 0 : kPink) && r.absorbed == 0 && !r.to_hood && r.true_damage == 0,
              "the real pink result is the original fixed segment; true damage uses the separate path");
    } else {
        CHECK_EQ(r.raw,0,"no new pink segment outside the live window");
    }
    CHECK_EQ(events(EventType::EVENT_TAKE_DAMAGE,DamageKind::FIXED,kPink),int(live && !immune),"expected one fixed tick or none");
    CHECK_EQ(events(EventType::EVENT_TAKE_DAMAGE,DamageKind::TRUE_DMG,kPink),int(immune),"true damage occurs only behind live immunity");
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK_EQ(ctx.ws.last_heal_amount[kFoe],immune ? std::min(kMax/8,kMax-hp) : 0,
             "first-only 170 recovery comes from real missing HP; a later 21509 does not heal");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_DAMAGE_IMMUNED && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.amount == red;
    }),int(immune),"170's separate red immunity is distinct from the 1531 fixed/true events");
    CHECK(red > 0 && hp+ctx.ws.last_heal_amount[kFoe]-target.hp() == (immune ? 0 : red)+kPink*int(live),
          "HP change separates ordinary red and ward healing from the original fixed/true tick");
}

void absorbed_control() {
    // Direct FSM control only: 1342 is the native, not-yet-clone-audited hood producer.
    Source game(fixture(true),kSeed);
    const auto& ctx = game.context();
    const auto& hood = pet(ctx,kFoe).skills[0];
    const auto& hit = hood.effectBranches().at(SkillExecResult::HIT);
    const auto& args = hit.back().effect.args.owned_int_args;
    CHECK(hood.id == kHood && hood.type == SkillType::Attribute && hit.size() == 4 &&
              hit[0].effect.id == 885 && hit[1].effect.id == 1239 && hit[2].effect.id == 847 &&
              hit[3].effect.id == 1342 && args.size() == 3 && args[2] == 400,
          "complete real 27331 carries the 400-point hood alongside its three original clauses");
    const int pp = hood.pp;
    turn(game,Action::Skip,0,Action::SelectSkill,0);
    CHECK(hood.pp == pp-1 && pet(ctx,kFoe).hood_bank_.quantity_of(1342) == 400,
          "a genuine paid skill grants the actual pink-only hood");
    const auto& move = pet(ctx,kOwner).skills[0];
    carrier(move);
    const int hp = pet(ctx,kFoe).hp(), caster_pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,0,Action::Skip,0);
    const auto& r = ctx.resolvedPink;
    std::cout << "1531 full absorption: raw/final/absorbed=" << r.raw << '/' << r.final << '/' << r.absorbed
              << " hood left=" << pet(ctx,kFoe).hood_bank_.quantity_of(1342) << std::endl;
    CHECK(r.actor == kOwner && r.target == kFoe && r.tier == PinkDamageTier::FIXED && r.raw == kPink &&
              r.final == 0 && r.absorbed == kPink && pet(ctx,kFoe).hood_bank_.quantity_of(1342) == 400-kPink &&
              pet(ctx,kFoe).hp() == hp && move.pp == caster_pp-1,
          "genuine absorption gives zero final but does not qualify for true damage");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.actor == kOwner && e.target == kFoe &&
               (e.type == EventType::EVENT_DAMAGE_IMMUNED || e.type == EventType::EVENT_TAKE_DAMAGE);
    }),0,"pure hood absorption is neither an immunity event nor an HP hit of either kind");
}

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed);
    const int start = opening(mother);
    CHECK_EQ(opening(direct),start,"independent full casts reach the same original window");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent full 27020 casts");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    nodes(replay,start,true);
    parked.matches(replay,"copied actual open window, raw fatigue and RNG");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1,Action::ChoosePet,1);
    nodes(other,start,false);
    CHECK(other.on_stage[kOwner] == 1 && other.on_stage[kFoe] == 1,"real different choices use different active roster slots");
    damage(*sibling,Action::Skip,0,false,false,false);
    const Exact alternate(other);
    parked.matches(root,"the actual double switch leaves the source parked");
    parked.matches(replay,"the actual double switch leaves the replay's live nodes intact");

    auto compare = [&](auto play) {
        const Exact before(direct.context());
        play(*fork);
        before.matches(direct.context(),"stepping the replay leaves independent play parked");
        play(direct);
        Exact(direct.context()).matches(replay,"same real turn: complete checkpoints, timers and draws");
        parked.matches(root,"replay never mutates the source decision");
        alternate.matches(other,"replay never mutates the alternate roster branch");
    };
    compare([](auto& game) { damage(game,Action::ChoosePet,1,true,true,false); });
    compare([](auto& game) { damage(game,Action::SelectSkill,1,true,true,false); });
    // Directed MUT: remove only the copied second-mover node here; the following
    // turn must fail at 1531_LIVE_TRUE_TICK, not at clone admission or a bucket comparison.
    compare([](auto& game) { damage(game,Action::SelectSkill,1,false,true,true); });
    nodes(replay,start,false);
    compare([](auto& game) { damage(game,Action::Skip,0,false,false,false); });
    std::cout << "99224 PASS: real fixed/true ticks, expiry and complete clone replay" << std::endl;
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    absorbed_control();
    test();
}
