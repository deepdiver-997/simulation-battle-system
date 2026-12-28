// Authentic 37386 consumes a real Burn and applies original Icebound only on successful cure.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 2158, kFull = 37386, kBurnMove = 30965, kWard = 21506, kBasic = 10037;
constexpr int kMax = 7200, kBurn = int(AbnormalStatusId::Burn), kIce = int(AbnormalStatusId::Icebound);

std::array<SeerRobot,2> fixture() {
    const auto caster = scenario::make_pet(1,"actual original self-Burn recipient",{kFull,kBasic,kBasic,kBasic,kBasic},210,220,kMax);
    const auto bar = std::array{kBurnMove,kWard,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"genuine original Burn and ward caster",bar,155,180,8600);
    const auto reserve = scenario::make_pet(2,"actual different unfrozen target",bar,155,180,8600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void setup(Source& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    if (slot == 0) check_native(move,756,{100,kBurn});
    else check_native(move,48,{5});
    CHECK(move.id == (slot == 0 ? kBurnMove : kWard) && move.must_hit == (slot == 1),"authentic original control preparation keeps true hit policy and co-carrier");
    const int round = ctx.roundCount, self = pet(ctx,kOwner).hp(), pp = move.pp;
    SbsRng rng(ctx.rng());
    if (slot == 0) {
        CHECK(rng.next()%100 < move.accuracy,"genuine original Burn hits with unmodified natural ticket");
        rng.next();
    }
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),"actual setup uses finite original PP and exact native dice");
    if (slot == 0) CHECK(ctx.get_abnormal_status_end_round(kOwner,kBurn) == round+2 && ctx.has_active_abnormal_status(kOwner,kBurn) &&
                             self-pet(ctx,kOwner).hp() == ctx.ws.raw_attack_damage[kFoe],"actual late Burn lands after the earlier recipient's current action-start cycle");
    else CHECK(ctx.is_immune(kFoe,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT),"real original ancient ward is separate from native self cure");
}

void cast(auto& game,bool cured,bool frozen,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,kEffect,{kIce});
    CHECK(move.id == kFull && move.type == SkillType::Special && !move.must_hit && move.accuracy == 95 &&
              move.priority == 0 && move.power == 140 && move.maxPP == 5 && move.carryEffects.empty(),
          "true native complete carrier retains original attributes, natural hit and finite PP");
    const int self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp, round = ctx.roundCount;
    const int original_burn = ctx.get_abnormal_status_end_round(kOwner,kBurn);
    CHECK(cured == (!miss && ctx.has_active_abnormal_status(kOwner,kBurn)),"self cure comparison begins with genuine operational abnormal-state condition");
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    CHECK((rng.next()%100 >= move.accuracy) == miss,"actual native attack uses its own true success or miss");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = target-pet(ctx,kFoe).hp();
    const int burn_paid = original_burn > round ? kMax/8 : 0;
    CHECK((red > 0) == !miss && red == ctx.ws.raw_attack_damage[kOwner] && self-pet(ctx,kOwner).hp() == burn_paid && pp-move.pp == 1 &&
              cursor(ctx) == std::pair(rng.state(),rng.draw_count()),"native action-start Burn debit settles before cure, independently of the real red and finite PP");
    if (cured) CHECK_EQ(ctx.get_abnormal_status_end_round(kOwner,kBurn),0,"true original successful cure clears exact raw self timer before natural expiry");
    CHECK(ctx.get_abnormal_status_end_round(kFoe,kIce) == (frozen ? round+2 : 0) && ctx.has_active_abnormal_status(kFoe,kIce) == frozen,
          "target only receives actual original Icebound on successful cure and no opposing ward");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kIce;
    }),int(frozen),"true actual Icebound can be distinguished in full native tape");
}

void reply(auto& game,bool frozen) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[2];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"genuine ordinary response uses original finite attack");
    const int self = pet(ctx,kOwner).hp(), pp = move.pp;
    SbsRng rng(ctx.rng());
    if (!frozen) rng.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,2);
    fresh_decision(ctx);
    CHECK((self-pet(ctx,kOwner).hp() > 0) == !frozen && pp-move.pp == int(!frozen) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "actual original Icebound blocks a genuine selected attack before PP and variance, and expiry releases it");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG agree");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), ward(fixture(),1234u), empty(fixture(),1234u), miss(fixture(),14u);
    setup(mother,0);
    setup(direct,0);
    setup(ward,1);
    setup(ward,0);
    cast(mother,true,true);
    cast(direct,true,true);
    cast(ward,true,false);
    cast(empty,false,false);
    cast(miss,false,false,true);
    const auto& root = mother.context();
    const int expiry = root.get_abnormal_status_end_round(kFoe,kIce);
    const Exact parked(root);
    parked.matches(direct.context(),"same genuine prior Burn, actual native cure and resulting frozen decision independently reproduce state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe,kIce),expiry,"2158 clone retains the actual Icebound timer caused by successful native cure");
    parked.matches(replay,"actual cured and icebound sides retain exact independent state at admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::Skip);
    submit(*sibling,kFoe,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && !other.has_active_abnormal_status(kFoe,kIce),"real replacement does not inherit different creature's Icebound");
    reply(*sibling,false);
    const Exact alternate(other);
    for (bool frozen : {true,false}) {
        const Exact before(direct.context());
        reply(*fork,frozen);
        before.matches(direct.context(),"copied actual Icebound and later expiry cannot advance independent battle");
        reply(direct,frozen);
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, buckets, RNG and complete tape match");
        parked.matches(root,"actual advancing clone cannot overwrite original cure and Icebound");
        alternate.matches(other,"real different target remains independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
