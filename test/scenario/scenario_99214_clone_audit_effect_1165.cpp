// Real 25815 [48,47,1165]: a genuine attack arms two future rounds of
// Attribute hit-effect invalidation, not skill rejection or forced misses.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 25815, kBuff = 20065, kBasic = 10037;
constexpr int kEffect = 1165, kPending = 1165000;
constexpr State kDetect = State::BATTLE_ROUND_END, kApply = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,140,5500);
    const auto foe = scenario::make_pet(2,"audit target",{kBuff,kBasic,kBasic,kBasic,kBasic},100,140,6000);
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
    CHECK_EQ(ctx.roundCount,round+1,"true inputs advance one untouched decision");
}

const ContinuousEffect* node(const BattleContext& ctx,State timing) {
    const auto& bucket = ctx.skills_effects.at(timing,kOwner);
    const auto it = std::find_if(bucket.begin(),bucket.end(),[](const auto& p) { return p.second.source_id_ == kEffect; });
    return it == bucket.end() ? nullptr : &it->second;
}

bool sealed(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.rule_center_.entries(),[](const auto& t) {
        return t.category == RuleCategory::SEAL && t.source_effect_id == kEffect;
    });
}

void check_window(const BattleContext& ctx,int original) {
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK((move.id == kMove && move.must_hit && move.type == SkillType::Attribute && move.accuracy == 100 && move.priority == 0 &&
           move.maxPP == 5 && move.carryEffects.empty() && hit.size() == 3 && hit[0].effect.id == 48 && hit[1].effect.id == 47 &&
           hit[2].effect.id == kEffect && hit[2].effect.args.owned_int_args == std::vector{kOwner,kFoe,3,2}),
          "the whole real 25815 has all original clauses and native skill properties");
    for (State timing : {kDetect,kApply}) {
        const auto* n = node(ctx,timing);
        const bool detect = timing == kDetect;
        CHECK(n && n->getTriggerState() == timing && n->getRegisteredRound() == original && n->getDurationRounds() == (detect ? 3 : 5) &&
                  n->valid_id_ == ctx.round_effect_valid_id[kOwner] && n->owner() == kOwner && !n->once_ &&
                  n->scope_ == EffectScope::ON_STAGE && n->isRoundEffect() && !n->isExpired(ctx.roundCount),
              "the two original live nodes preserve separate durations, payload, timing and epoch");
        const auto& e = *n->getEffect();
        CHECK((e.logic == hit[2].effect.logic && EffectFactory::is_clone_audited(e) &&
               e.args.owned_int_args == (detect ? std::vector{kOwner,0,2} : std::vector{kOwner,0}) &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{detect ? 3 : 2}),
              "genuine two- and three-int runtime shapes share the audited clause without changing payload");
    }
    for (int id : {48,47}) {
        CHECK(std::ranges::any_of(ctx.rule_center_.entries(),[&](const auto& t) {
            return t.source_effect_id == id && t.target == kOwner && !ctx.rule_center_.is_expired(t,ctx.roundCount);
        }),"both original coeffects materialized their own live immunity tickets");
    }
}

void prepare(Source& game,bool attack) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount, own_hp = pet(ctx,kOwner).hp(), pp = pet(ctx,kOwner).skills[0].pp;
    CHECK(!node(ctx,kDetect) && !node(ctx,kApply) && !battle_int_slot(ctx,kPending),"no fabricated state before the real cast");
    turn(game,Action::SelectSkill,0,attack ? Action::SelectSkill : Action::Skip,1);
    CHECK(pet(ctx,kOwner).skills[0].pp == pp-1 && (pet(ctx,kOwner).hp() < own_hp) == attack,
          "the full native cast spends PP, and only the genuine opposing attack results in red");
    CHECK(battle_int_slot(ctx,kPending).value_or(0) == (attack ? 2 : 0) && !sealed(ctx),
          "only real attack detection arms two pending future uses; current round is not sealed");
    check_window(ctx,round);
}

void attribute(auto& game,bool blocked,int pending) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,4,{5,100,1});
    const int accuracy = ctx.ability_levels[kFoe][5], pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::Skip,0,Action::SelectSkill);
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kOwner && e.target == kFoe && e.amount == kEffect &&
               e.grant_id > 0 && e.blocked;
    }),int(blocked),"1165 copied pending seal suppresses the actual Attribute hit effect");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_HIT && e.actor == kFoe; }),
             1,"even the hit-effect-blocked real Attribute action still hits");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_SKILL_INVALID && e.actor == kFoe; }),
             0,"the original hit-effect seal does not become complete skill invalidation");
    CHECK(move.id == kBuff && move.pp == pp-1 && ctx.ability_levels[kFoe][5] == accuracy+int(!blocked) && !sealed(ctx),
          "authentic PP and stage outcomes follow the seal; the temporary daily grant retires naturally");
    CHECK(battle_int_slot(ctx,kPending) == pending,"the typed pending counter decreases only in the true application window");
    std::cout << "1165: round=" << ctx.roundCount-1 << " blocked=" << blocked << " pending=" << pending
              << " accuracy=" << ctx.ability_levels[kFoe][5] << std::endl;
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round,label << ": actual raw anomaly timers differ");
    }
};

void test() {
    Source mother(fixture(),1234u),direct(fixture(),1234u),no_attack(fixture(),1234u);
    prepare(mother,true);
    prepare(direct,true);
    prepare(no_attack,false);
    attribute(no_attack,false,0);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"both authentic initial attacks reached the same pending typed count");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay,0);
    CHECK(battle_int_slot(replay,kPending) == 2,"the admitted decision retains the genuine pending count two");
    parked.matches(replay,"coeffects, pending counter and both original runtime nodes survived admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int hp = pet(other,kOwner).hp(), pp = pet(other,kFoe).skills[1].pp;
    turn(*sibling,Action::Skip,0,Action::SelectSkill,1);
    CHECK(pet(other,kOwner).hp() < hp && pet(other,kFoe).skills[1].pp == pp-1,"different genuine attack is not blocked by the Attribute hit-effect seal");
    CHECK(battle_int_slot(other,kPending) == 2,"1165 copied detector refreshes pending after an actual alternate attack");
    attribute(*sibling,true,1);
    attribute(*sibling,true,0);
    attribute(*sibling,false,0);
    const Exact alternate(other);
    parked.matches(root,"alternate actual attacks do not refresh or consume source");
    parked.matches(replay,"alternate actual attacks do not advance main replay");
    for (const auto& [block,pending] : {std::pair{true,1},std::pair{true,0},std::pair{false,0}}) {
        const Exact before(direct.context());
        attribute(*fork,block,pending);
        before.matches(direct.context(),"main continuation does not advance independent play");
        attribute(direct,block,pending);
        Exact(direct.context()).matches(replay,"matched actual effects, HP, PP, stages, timers, typed storage, buckets, RNG and tape");
        parked.matches(root,"paired continuation leaves source intact");
        alternate.matches(other,"paired continuation leaves refreshed alternative path intact");
    }
    CHECK(other.roundCount == replay.roundCount+1,"a real extra attack extended the alternate application sequence by one turn");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
