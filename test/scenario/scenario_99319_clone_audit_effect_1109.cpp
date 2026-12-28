// Original 26131 keeps all four co-carriers. 25840 isolates genuine TEAM replacement continuity.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1109, kFull = 26131, kTeam = 25840, kBoost = 20010;
constexpr int kClear = 10163, kAbsorb = 17594, kWound = 20343, kBasic = 10037, kMax = 7200, kFoeHp = 18000;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kFull,kTeam,kBoost,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"actual TEAM clear listener caster",bar,230,220,kMax);
    const auto reserve = scenario::make_pet(1,"real independent replacement",bar,230,220,kMax);
    const auto foe = scenario::make_pet(2,"real clear and absorb opponent",{kClear,kAbsorb,kWound,kBasic,kBasic},150,180,kFoeHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int watcher(const BattleContext& ctx,int start) {
    int found = -1;
    for (const auto& [id,w] : ctx.event_center_.watchers()) {
        if (w.owner != kOwner || w.type != EventType::EVENT_STAT_BOOSTS_LOST || w.register_round+w.duration_rounds <= ctx.roundCount) continue;
        CHECK(found < 0 && w.register_round == start && w.duration_rounds == 3 && w.scope_ == WatcherScope::TEAM && !w.once &&
                  w.source_effect_id == 0 && w.clone_copyable && w.fn,"genuine live cloned TEAM listener retains original owned metadata and lifespan");
        found = id;
    }
    return found;
}

void open(Source& game,bool full) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[int(!full)];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto ids = full ? std::vector{1014,532,597,kEffect} : std::vector{191,1084,kEffect};
    const auto args = full ? std::vector{std::vector{kOwner,kFoe,1,2},std::vector{kOwner,kFoe,4,3},
                                      std::vector{kOwner,kFoe,4,3},std::vector{kOwner,kFoe,3,3}}
                           : std::vector{std::vector{kOwner,kFoe,4},std::vector{kOwner,kFoe,250},std::vector{kOwner,kFoe,3,3}};
    CHECK(move.id == (full ? kFull : kTeam) && move.must_hit && move.type == SkillType::Attribute && move.maxPP == 5 &&
              move.accuracy == 100 && move.priority == 0 && hit.size() == ids.size(),"actual native complete carriers retain original hit policy, priority and PP");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                         EffectFactory::is_clone_audited(hit[i].effect),"actual co-carrier order and original audited identity preserved");
    const int self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    if (full) rng.next();
    submit(game,kOwner,Action::SelectSkill,int(!full));
    submit(game,kFoe,full ? Action::SelectSkill : Action::Skip,full ? 2 : 0);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && self-pet(ctx,kOwner).hp() == (full ? kMax/5 : 0) &&
              ctx.ability_levels[kOwner][0] == (full ? 2 : 0) && watcher(ctx,0) >= 0 &&
              cursor(ctx) == std::pair(rng.state(),rng.draw_count()),"original actual wound and authentic boosted stage establish a legal live TEAM decision");
    if (full) {
        CHECK(target-pet(ctx,kFoe).hp() == kFoeHp/3,"real 597 co-carrier spends its own first fixed debit separately from future 1109");
        CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.level_delta == 2; }),6,
                 "actual 1014 co-carrier applies one +2 event to each of all six original slots");
    } else CHECK(ctx.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT),"original 191 remains an independent actual ward");
}

struct Hit { int incoming,fixed,heal; bool operator==(const Hit&) const = default; };

Hit react(auto& game,int foe_slot,bool not_empty,bool matches,bool boost=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[foe_slot];
    if (foe_slot == 0) check_native(move,33,{});
    const int self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    if (!move.must_hit) CHECK(rng.next()%100 < move.accuracy,"genuine original clear naturally lands");
    rng.next();
    submit(game,kOwner,boost ? Action::SelectSkill : Action::Skip,boost ? 2 : 0);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int incoming = ctx.ws.raw_attack_damage[kFoe], fixed = target-pet(ctx,kFoe).hp(), heal = pet(ctx,kOwner).hp()-self+incoming;
    CHECK_EQ(fixed,matches ? kFoeHp/3 : 0,"1109 copied TEAM watcher alone pays the actual maximum-HP fixed debit on genuine clear");
    CHECK(incoming > 0 && pp-move.pp == 1 && heal >= 0 && (matches || heal == 0) &&
              ctx.ability_levels[kOwner][0] == 0 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "real original clear or absorb red, owner stage loss, finite PP and RNG remain separate from 1109");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kOwner && e.stat_loss_kind == foe_slot;
    }),int(not_empty),"native real clear versus real absorb has distinct original stat-loss kind");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == fixed;
    }),int(matches),"genuine 1109 fixed event matches landed amount and attribution");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == heal;
    }),int(heal > 0),"original capped actual healing has its own event distinct from genuine counter-fix");
    return {incoming,fixed,heal};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and exact RNG match");
    }
};

void replace(auto& game) {
    const auto& ctx = game.context();
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::ChoosePet,1);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kOwner] == 1 && watcher(ctx,0) >= 0 && cursor(ctx) == rng,"original TEAM watcher outlives actual different caster and does not touch RNG");
}

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), team(fixture(),1234u), team_direct(fixture(),1234u);
    open(mother,true);
    open(direct,true);
    open(team,false);
    open(team_direct,false);
    const Exact team_parked(team.context());
    auto team_copy = team.clone();
    team_parked.matches(team_copy->context(),"genuine independent team carrier keeps original watcher decision");
    replace(*team_copy);
    replace(team_direct);
    const auto from_replacement = react(*team_copy,0,true,true,true);
    CHECK(from_replacement == react(team_direct,0,true,true,true) && from_replacement.fixed == kFoeHp/3,
          "true newly boosted replacement is recognized by original retained listener and independently matches actual native replay");
    Exact(team_direct.context()).matches(team_copy->context(),"actual TEAM switch and its native clear behavior match exactly");
    CHECK(watcher(team_copy->context(),0) < 0,"original TEAM window expires at the actual boundary");
    const auto expired = react(*team_copy,0,true,false,true), expired_ref = react(team_direct,0,true,false,true);
    CHECK(expired == expired_ref,"genuinely renewed positive stage does not resurrect expired listener");
    Exact(team_direct.context()).matches(team_copy->context(),"later genuine clear after expiry checks exact full state");
    team_parked.matches(team.context(),"real replacement cannot affect original live TEAM source");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"exact full independent 26131 with all shared skills reaches legal TEAM decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const int handle = watcher(replay,0);
    CHECK(handle >= 0 && handle == watcher(root,0),"true admitted live watcher retains original handle");
    parked.matches(replay,"genuine exact cloned original ward and its own nondefault stages retained");
    auto sibling = mother.clone();
    const auto absorb = react(*sibling,1,true,false);
    CHECK(absorb.incoming > 0 && sibling->context().ability_levels[kFoe][0] == 2,"actual original absorb transfers stages and must not qualify as a clear");
    const Exact different(sibling->context());
    for (int i=0; i<2; ++i) {
        const Exact before(direct.context());
        const auto actual = react(*fork,0,i == 0,i == 0);
        if (i == 0) CHECK(actual.heal > 0 && actual.fixed == kFoeHp/3,"actual native distinct wound is healed by the true watcher");
        before.matches(direct.context(),"cloned real watcher cannot advance independent play");
        CHECK(actual == react(direct,0,i == 0,i == 0),"actual clear versus genuine empty clear results match independently");
        Exact(direct.context()).matches(replay,"true red, finite PP, exact HP, stages, RNG, buckets and full tape agree");
        parked.matches(root,"actual clone cannot mutate live original listener and full native state");
        different.matches(sibling->context(),"actual alternative absorb cannot inherit true clear branch side effects");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
