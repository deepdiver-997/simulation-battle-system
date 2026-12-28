// Complete 32931 [478,1428] retains its attribute seal and the native
// immediate six-stage drop followed by its genuine ROUND_START three-stage tick.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1428;
constexpr int kMove = 32931, kBuff = 20065, kMist = 20012, kBasic = 10037;
constexpr State kTiming = State::BATTLE_ROUND_START;
using Stages = std::array<int,BattleContext::kAbilityLevelSlotCount>;
constexpr Stages kFlat{}, kInitial{-1,-1,-1,-1,-1,-1}, kLater{-2,-2,-1,-1,-2,-1};

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,140,5500);
    const auto foe = scenario::make_pet(2,"audit target",{kBuff,kBasic,kMist,kBasic,kBasic},100,140,6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"genuine action choices advance a legal decision");
}

const ContinuousEffect* node(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(kTiming,kOwner);
    const auto it = std::find_if(bucket.begin(),bucket.end(),[](const auto& p) { return p.second.source_id_ == kEffect; });
    return it == bucket.end() ? nullptr : &it->second;
}

const RuleTicket* seal(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) if (t.source_effect_id == 478) return &t;
    return nullptr;
}

void live(const BattleContext& ctx,int cast_round) {
    const auto* n = node(ctx);
    CHECK(n && n->getTriggerState() == kTiming && n->getDurationRounds() == 2 && n->getRegisteredRound() == cast_round &&
              !n->isExpired(ctx.roundCount) && n->owner() == kOwner && n->scope_ == EffectScope::ON_STAGE &&
              n->valid_id_ == ctx.round_effect_valid_id[kOwner] && !n->once_,
          "original first-mover window uses its cast round and keeps the real ON_STAGE metadata");
    const auto& e = *n->getEffect();
    const auto& original = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[1].effect;
    CHECK((e.logic == original.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector{kOwner,kFoe} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{2}),
          "only the actual owned two-int tick is tagged; the complete other skill args remain unmodified");
    CHECK(seal(ctx) && seal(ctx)->category == RuleCategory::SEAL && seal(ctx)->target == kFoe && seal(ctx)->remaining_rounds == 1,
          "original 478 two-round Attribute seal is genuinely present with one remaining round");
}

int prepare(Source& game,bool mist) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK((move.id == kMove && move.type == SkillType::Special && move.power == 150 && move.accuracy == 95 && !move.must_hit &&
           move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty() && hit.size() == 2 &&
           hit[0].effect.id == 478 && hit[0].effect.args.owned_int_args == std::vector{kOwner,kFoe,2} && hit[1].effect.id == kEffect &&
           hit[1].effect.args.owned_int_args == std::vector{kOwner,kFoe,100,2,0,-1,0,-1,0,0}),
          "full real 32931 preserves both native skill slices including the original extra 1428 integers");
    const auto& ward = pet(ctx,kFoe).skills[2];
    check_native(ward,47,{5});
    const auto before = ctx.rng().state();
    turn(game,Action::Skip,0,mist ? Action::SelectSkill : Action::Skip,2);
    CHECK(ward.id == kMist && ward.must_hit && ctx.rng().state() == before &&
              ctx.is_immune(kFoe,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT) == mist,
          "real 20012 creates the actual independent Mist gate without shifting the natural cursor");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size(), draws = std::size_t(ctx.rng().draw_count());
    turn(game,Action::SelectSkill,0,Action::Skip);
    CHECK(move.pp == pp-1 && ctx.rng().draw_count() == draws+2 && pet(ctx,kFoe).hp() < hp && !ctx.is_second_mover(kOwner),
          "the genuine attack naturally hits at its original accuracy and spends one finite PP");
    CHECK(std::ranges::equal(ctx.ability_levels[kFoe],mist ? kFlat : kInitial),"native immediate phase changes all six real stages except under actual Mist");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.level_delta == -1; }),
             mist ? 0 : 6,"true stage events confirm the complete immediate shift or real immunity");
    live(ctx,round);
    return hp-pet(ctx,kFoe).hp();
}

void step(auto& game,bool mist,bool active,bool attribute=false) {
    const auto& ctx = game.context();
    const int slot = attribute ? 0 : 1;
    const auto& move = pet(ctx,kFoe).skills[slot];
    const int pp = move.pp,hp = pet(ctx,kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    const int old_accuracy = ctx.ability_levels[kFoe][5];
    turn(game,Action::Skip,0,Action::SelectSkill,slot);
    CHECK(std::ranges::equal(ctx.ability_levels[kFoe],mist ? kFlat : kLater),"1428 copied round-start node applies only Attack, Special Attack and Speed drops");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.state == int(kTiming) && e.target == kFoe && e.level_delta == -1;
    }),active && !mist ? 3 : 0,"actual runtime stage events distinguish the live and expired or genuinely Mist-blocked tick");
    if (attribute) {
        CHECK(move.id == kBuff && pet(ctx,kOwner).hp() == hp && ctx.ability_levels[kFoe][5] == old_accuracy,
              "as originally configured, the separate 478 seal blocks the real Attribute and its own boost");
        CHECK_EQ(count_events(ctx,from,[](const auto& e) {
            return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.target == kFoe && e.amount == 478 && e.blocked;
        }),1,"the alternate actual action resolves against the genuine distinct 478 seal");
    } else {
        CHECK(move.id == kBasic && move.must_hit && pet(ctx,kOwner).hp() < hp,"the real ordinary attack is not affected by the separate Attribute seal");
    }
    CHECK(move.pp == pp-1 && !seal(ctx),"original finite PP and natural 478 expiration remain unchanged");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::uint64_t draws;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),draws(ctx.rng().draw_count()) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && draws == ctx.rng().draw_count(),label << ": raw timers and true RNG draws");
    }
};

void test() {
    Source mother(fixture(),1234u),direct(fixture(),1234u),mist(fixture(),1234u);
    const int red = prepare(mother,false), straight = prepare(direct,false), warded = prepare(mist,true);
    CHECK(red == straight && red > warded && mother.context().rng().state() == mist.context().rng().state(),
          "same natural rolls; genuine Special Defense reduction changes the actual opening red compared to Mist");
    step(mist,true,true);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"genuine independent casts armed the same original decisions");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    live(replay,root.roundCount-1);
    parked.matches(replay,"the genuine six-stage reduction, seal and live tick are copied");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    step(*sibling,false,true,true);
    const Exact alternate(other);
    parked.matches(root,"genuine alternative Attribute leaves original decision intact");
    parked.matches(replay,"genuine alternate action leaves main replay untouched");
    for (bool active : {true,false}) {
        const Exact before(direct.context());
        step(*fork,false,active);
        before.matches(direct.context(),"replay input cannot change independent play");
        step(direct,false,active);
        Exact(direct.context()).matches(replay,"actual same-seed red, PP, stages, raw timers, buckets and tape agree through expiry");
        parked.matches(root,"main continuation leaves parked source unchanged");
        alternate.matches(other,"main continuation leaves separate actual Attribute branch unchanged");
    }
    CHECK(!node(replay),"natural expiry removes the original runtime window");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
