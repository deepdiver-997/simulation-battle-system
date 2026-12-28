// Real 35789 [820:1,1]. Its database assembly calls the survival check
// before red: a target alive before the hit can still be KO'd later that turn.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0,kFoe = 1,kMove = 35789,kBasic = 10037,kEffect = 820;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(bool lethal=false) {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},120,160,5500);
    const auto foe = scenario::make_pet(2,"audit target",{kBasic,kBasic,kBasic,kBasic,kBasic},200,140,lethal ? 60 : 6500);
    const auto reserve = scenario::make_pet(3,"audit reserve",{kBasic,kBasic,kBasic,kBasic,kBasic},210,140,6000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action a,int own_slot,Action b,int foe_slot=0) {
    submit(game,kOwner,a,own_slot);
    submit(game,kFoe,b,foe_slot);
}

const ContinuousEffect* node(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(kTiming,kOwner);
    const auto it = std::find_if(bucket.begin(),bucket.end(),[](const auto& p) { return p.second.source_id_ == kEffect; });
    return it == bucket.end() ? nullptr : &it->second;
}

void check_node(const BattleContext& ctx,int start) {
    const auto* n = node(ctx);
    CHECK(n && n->getRegisteredRound() == start && n->getDurationRounds() == 1 && n->getTriggerState() == kTiming &&
              n->owner() == kOwner && n->scope_ == EffectScope::ON_STAGE && n->valid_id_ == ctx.round_effect_valid_id[kOwner] &&
              !n->once_ && !n->isExpired(ctx.roundCount),"one actual NextRounds runtime +1 exists with its original epoch and timing");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
    CHECK((e.logic == cast.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector{kOwner,1} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{2}),
          "runtime owned two-int payload shares genuine audited identity without altering the original DB args");
}

void cast(Source& game,bool lethal,bool natural_hit) {
    const auto& ctx = game.context();
    const auto& cast = pet(ctx,kOwner).skills[0];
    check_native(cast,kEffect,{1,1});
    CHECK(cast.id == kMove && cast.type == SkillType::Physical && cast.power == 120 && cast.accuracy == 95 && !cast.must_hit &&
              cast.priority == 0 && cast.maxPP == 10 && cast.critical_strike_rate == 0.0f && cast.carryEffects.empty() &&
              cast.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "real assembly explicitly runs the gate in SKILL_EFFECT; no reassignment to later stages");
    const int hp = pet(ctx,kFoe).hp(),pp = cast.pp,round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    const int roll = witness.next()%100;
    CHECK((roll < cast.accuracy) == natural_hit,"original seed gives the desired natural hit or miss without edits");
    if (natural_hit) witness.next();
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,0,Action::Skip);
    CHECK(cast.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "original finite PP, natural 95% gate and only genuine landed red variance");
    if (lethal) {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.roundCount == round && ctx.need_input() &&
                  ctx.current_player_id_ == kFoe && pet(ctx,kFoe).hp() == 0 && ctx.last_damage_actor[kFoe][0] == kOwner,
              "genuine lethal red reaches the original in-round forced replacement decision");
        CHECK_EQ(count_events(ctx,from,[](const auto& e) {
            return e.type == EventType::EVENT_OPPONENT_DEFEATED && e.actor == kOwner && e.target == kFoe;
        }),1,"real defeat is recorded before the intended replacement");
    } else {
        fresh_decision(ctx);
        CHECK((pet(ctx,kFoe).hp() < hp) == natural_hit && pet(ctx,kFoe).hp() > 0,"natural miss leaves real HP untouched, landed red leaves a survivor");
    }
    if (natural_hit) check_node(ctx,round+1);
    else CHECK(!node(ctx),"genuine miss does not arm the NextRounds window");
    std::cout << "820: roll=" << roll << " hit=" << natural_hit << " lethal=" << lethal << " owner_next=" << bool(node(ctx)) << std::endl;
}

struct Duel { int incoming,outgoing; bool operator==(const Duel&) const = default; };

Duel duel(auto& game,bool bonus) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[1];
    const auto& foe = pet(ctx,kFoe).skills[0];
    const int a = own.pp,b = foe.pp,own_hp = pet(ctx,kOwner).hp(),foe_hp = pet(ctx,kFoe).hp();
    CHECK(own.id == kBasic && foe.id == kBasic && own.priority == 0 && foe.priority == 0 && own.must_hit && foe.must_hit,
          "unchanged actual attacks differ in base speed, not skill priority");
    turn(game,Action::SelectSkill,1,Action::SelectSkill);
    fresh_decision(ctx);
    const Duel d{own_hp-pet(ctx,kOwner).hp(),foe_hp-pet(ctx,kFoe).hp()};
    CHECK_EQ(ctx.ws.preemptive_level[kOwner],int(bonus),"820 copied NextRounds node applies +1 to the real probe");
    CHECK(ctx.ws.preemptive_level[kFoe] == 0 && ctx.is_second_mover(kFoe) == bonus && own.pp == a-1 && foe.pp == b-1 &&
              d.incoming > 0 && d.outgoing > 0,"genuine mover order and both actual red hits match living +1 or natural expiry");
    return d;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": authentic raw timers and RNG draws");
    }
};

unsigned miss_seed() {
    for (unsigned seed = 1234; seed < 1400; ++seed) {
        SbsRng rng(seed);
        if (rng.next()%100 >= 95) return seed;
    }
    CHECK(false,"a deterministic natural miss seed exists");
    return 0;
}

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed),miss(fixture(),miss_seed());
    cast(mother,false,true);
    cast(direct,false,true);
    cast(miss,false,false);
    duel(miss,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"actual independent first casts produce the same pending window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_node(replay,replay.roundCount);
    parked.matches(replay,"the already armed live node is physically materialized");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::SelectSkill,1,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && pet(other,kFoe).hp() < 6000 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "an actual alternate target is attacked without touching the original lead or battle");
    const Exact switched(other);
    parked.matches(root,"the real alternate switch does not advance the source");
    parked.matches(replay,"the real alternate switch does not advance replay");
    for (bool bonus : {true,false}) {
        const Exact before(direct.context());
        const Duel actual = duel(*fork,bonus);
        before.matches(direct.context(),"replay cannot advance independent game");
        CHECK(actual == duel(direct,bonus),"actual ordered damage agrees through ordinary expiry");
        Exact(direct.context()).matches(replay,"independent HP, PP, exact stages, raw timers, buckets, RNG and tape match");
        parked.matches(root,"paired actions do not advance source");
        switched.matches(other,"paired actions do not advance alternate actual replacement");
    }

    Source ko(fixture(true),kSeed),ko_direct(fixture(true),kSeed);
    cast(ko,true,true);
    cast(ko_direct,true,true);
    std::string error;
    std::unique_ptr<BattleCloneBranch> ko_fork;
    {
        std::lock_guard lock(ko.context().run_mutex);
        ko_fork = BattleClone::owned_at_decision(ko.context(),error);
    }
    CHECK(ko_fork,"the real pre-red gated boost survives actual KO replacement admission: " << error);
    const Exact ko_parked(ko.context());
    ko_parked.matches(ko_fork->context(),"genuine defeated target and earlier runtime node both copy");
    submit(*ko_fork,kFoe,Action::ChoosePet,1);
    submit(ko_direct,kFoe,Action::ChoosePet,1);
    fresh_decision(ko_fork->context());
    fresh_decision(ko_direct.context());
    check_node(ko_fork->context(),ko_fork->context().roundCount);
    const Duel ko_hit = duel(*ko_fork,true);
    CHECK(ko_hit == duel(ko_direct,true),"the actual old boost also takes effect after genuine replacement on equal policies");
    Exact(ko_direct.context()).matches(ko_fork->context(),"actual lethal lane matches independent continuation with original routing");
    ko_parked.matches(ko.context(),"KO branch left the genuine source decision parked");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
