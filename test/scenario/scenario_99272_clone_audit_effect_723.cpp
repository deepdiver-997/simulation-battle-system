// Real 34017 and 35062 attach native NextRounds negative priority only
// when actually moving second, without changing the opening turn's order.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kTwo = 34017, kOne = 35062, kBasic = 10037, kFast = 11043, kFaster = 16308, kNeutral = 20050;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot,2> fixture(bool early=false) {
    const auto moves = std::array{kTwo,kOne,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"next priority caster",moves,early ? 270 : 140,220,7200);
    const auto reserve = scenario::make_pet(2,"next priority reserve",moves,140,220,7200);
    const auto foe = scenario::make_pet(3,"next priority target",{kNeutral,kBasic,kFast,kFaster,kBasic},240,180,7400);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* live(const BattleContext& ctx) {
    for (const auto& [key,n] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (n.source_id_ == 723 && n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount)) return &n;
    }
    return nullptr;
}

void shape(const BattleContext& ctx,int start,int slot) {
    const auto* n = live(ctx);
    CHECK(n && n->getRegisteredRound() == start && n->getDurationRounds() == (slot == 0 ? 2 : 1) &&
              n->getTriggerState() == kTiming && n->owner() == kOwner && n->scope_ == EffectScope::ON_STAGE && !n->once_,
          "actual original exclusive NextRounds ammo stays caster-owned at the priority stage");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[slot].effectBranches().at(SkillExecResult::HIT).front().effect;
    CHECK((e.id == 723 && e.logic == cast.logic && e.args.owned_int_args == std::vector{kOwner,kFoe,slot == 0 ? 1 : 3} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3} &&
           EffectFactory::is_clone_audited(e) && !e.args.extra),"actual opponent timing payload owns original side and delta with audited identity");
}

int cast(Source& game,int slot,bool second,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& foe = pet(ctx,kFoe).skills[0];
    if (slot == 0) check_native(move,723,{2,1});
    else check_native(move,723,{1,3});
    check_native(foe,48,{5});
    CHECK(move.id == (slot == 0 ? kTwo : kOne) && move.type == (slot == 0 ? SkillType::Physical : SkillType::Special) &&
              move.power == (slot == 0 ? 140 : 120) && move.accuracy == 95 && !move.must_hit && move.priority == 0 &&
              move.maxPP == (slot == 0 ? 5 : 10) && move.carryEffects.empty() && foe.id == kNeutral && foe.must_hit && foe.priority == 0,
          "real full cast and ordering witness keep original skill properties and finite PP");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, foe_pp = foe.pp, round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    const int roll = witness.next()%100;
    CHECK((roll >= 95) == miss,"original 95 accuracy resolves from its actual natural ticket");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::SelectSkill,0);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(ctx.roundCount == round+1 && ctx.is_second_mover(kOwner) == second && red == ctx.ws.raw_attack_damage[kOwner] &&
              (red > 0) == !miss && move.pp == pp-1 && foe.pp == foe_pp-1 && ctx.ws.preemptive_level[kFoe] == 0 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual original opening order and red resolve before any future priority change");
    if (second && !miss) shape(ctx,round+1,slot);
    else CHECK(!live(ctx),"true early cast or natural miss creates no later opponent priority node");
    return red;
}

struct Duel { int received,dealt; bool operator==(const Duel&) const = default; };

Duel duel(auto& game,int slot,int down,bool own_first,int carried=0) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[2];
    const auto& foe = pet(ctx,kFoe).skills[slot];
    const int round = ctx.roundCount, a = own.pp, b = foe.pp, own_hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp();
    CHECK(own.id == kBasic && own.must_hit && foe.must_hit && foe.id == (slot == 1 ? kBasic : slot == 2 ? kFast : kFaster) &&
              own.priority == 0 && foe.priority == slot-1,"real original attacks establish actual neutral, +1 and +2 priorities");
    const int original = foe.priority;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    submit(game,kOwner,Action::SelectSkill,2);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    const Duel damage{own_hp-pet(ctx,kOwner).hp(),foe_hp-pet(ctx,kFoe).hp()};
    CHECK_EQ(ctx.ws.preemptive_level[kFoe],original-down+carried,"723 copied actual NextRounds node lowers the real opposing priority");
    CHECK(ctx.ws.preemptive_level[kOwner] == 0 && ctx.is_second_mover(kFoe) == own_first &&
              own.pp == a-1 && foe.pp == b-1 && ctx.rng().draw_count() == draws+2 && ctx.roundCount == round+1 &&
              damage.received > 0 && damage.dealt > 0,"actual legal move order and both finite-PP red outcomes follow affected or original values");
    std::vector<int> actors;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == int(DamageKind::NORMAL)) actors.push_back(e.actor);
        return false;
    });
    CHECK((actors == std::vector{own_first ? kOwner : kFoe,own_first ? kFoe : kOwner}),"true final red tape demonstrates actual reversal or genuine tie restored by base speed");
    std::cout << "723: round=" << round << " original=" << original << " delta=" << -down << " owner first=" << own_first << std::endl;
    return damage;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), strong(fixture(),1234u), early(fixture(true),1234u), missed(fixture(),14u);
    const int first = cast(mother,0,true), ref = cast(direct,0,true), before = cast(early,0,false);
    CHECK(first == ref && first == before && first > 0 && cast(missed,0,true,true) == 0,"same original red does not imply a future node on real early or missed path");
    cast(strong,1,true);
    duel(strong,3,3,true);
    duel(strong,3,0,false);
    duel(early,1,0,true);
    duel(missed,1,0,false);
    duel(missed,2,0,false);
    duel(missed,1,0,false,1);  // The actual missed-control exhibits the same legacy +1 carry after 11043.
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent complete later carrier reaches same genuine armed window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,1,0);
    parked.matches(replay,"successful legal clone holds actual prior red and upcoming subtractive node");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live(other),"genuine caster switch invalidates the original stage-bound window");
    duel(*sibling,1,0,false);
    const Exact alternate(other);
    const auto steps = std::array{std::tuple{1,1,true,0},std::tuple{2,1,false,0},std::tuple{1,0,false,1}};
    for (const auto [slot,down,first_actor,carried] : steps) {
        const Exact before_move(direct.context());
        const auto actual = duel(*fork,slot,down,first_actor,carried);
        before_move.matches(direct.context(),"copied true order does not advance the independent battle");
        const auto independent = duel(direct,slot,down,first_actor,carried);
        CHECK(actual == independent,"real matching priority lanes reproduce exact incoming and outgoing damage");
        Exact(direct.context()).matches(replay,"actual red, finite PP, stages, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"replaying priority cannot advance originally parked state");
        alternate.matches(other,"true actual switched caster and order stay isolated");
    }
    CHECK(!live(replay) && live(root),"original exclusive expiry does not consume mother window");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
