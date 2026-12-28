// Real 37134 [816:1] creates independent value-owned BLOCK callbacks.
// Two genuine uses and one actual reflection leave exactly one live charge.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0,kFoe = 1,kMove = 37134,kBasic = 10037;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},210,140,5500);
    const auto reserve = scenario::make_pet(2,"audit reserve",{kMove,kBasic,kBasic,kBasic,kBasic},210,140,5500);
    const auto foe = scenario::make_pet(3,"normal incoming",{kBasic,kBasic,kBasic,kBasic,kBasic},190,490,8800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual choices reach the next untouched round decision");
}

void arm(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,816,{1});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 140 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f &&
              move.carryEffects.empty(),"real whole 37134 retains its original finite PP and natural accuracy");
    for (int i = 0; i < 2; ++i) {
        const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
        const auto from = ctx.tape_.samples().size();
        SbsRng witness(ctx.rng());
        const int accuracy = witness.next()%100;
        const int variance = 217+witness.next()%39;
        CHECK(accuracy < move.accuracy,"the selected unforced sample naturally hits at original accuracy");
        turn(game,Action::SelectSkill,0,Action::Skip);
        const int red = hp-pet(ctx,kFoe).hp();
        CHECK(move.pp == pp-1 && red > 0 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && !ctx.crit_happened[kOwner],
              "both real attacks spend one PP and use actual accuracy and variance to cause red");
        CHECK_EQ(count_events(ctx,from,[](const auto& e) {
            return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kMove;
        }),1,"the authentic effect-bearing move was used once this round");
        std::cout << "816: arm " << i+1 << " accuracy=" << accuracy << " variance=" << variance << " red=" << red << std::endl;
    }
}

struct Hit { int raw,red,reflected; bool operator==(const Hit&) const = default; };

Hit incoming(auto& game,bool blocked,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    const int own = swap ? ctx.seerRobot[kOwner].elfPets[1].hp() : pet(ctx,kOwner).hp();
    const int foe = pet(ctx,kFoe).hp(),pp = move.pp;
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty(),"original 10037 naturally supplies plain red without any other effect");
    turn(game,swap ? Action::ChoosePet : Action::Skip,1,Action::SelectSkill);
    const Hit hit{ctx.ws.raw_attack_damage[kFoe],own-pet(ctx,kOwner).hp(),foe-pet(ctx,kFoe).hp()};
    CHECK(hit.raw > 0 && move.pp == pp-1 && ctx.rng().draw_count() == draws+1,"actual incoming attack spends one PP and original variance");
    CHECK(hit.red == (blocked ? 0 : hit.raw) && hit.reflected == (blocked ? hit.raw : 0),
          "816 copied remaining charge nulls real red and reflects exactly the pre-block amount once");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::TRUE_DMG) && e.amount == hit.raw;
    }),int(blocked),"a genuine immunity produces actual equal true damage; exhausted or switched branches do not");
    if (swap) CHECK(ctx.on_stage[kOwner] == 1,"real chosen reserve is now in stage");
    std::cout << "816: round=" << ctx.roundCount-1 << " raw=" << hit.raw << " red=" << hit.red
              << " reflected=" << hit.reflected << " stage=" << ctx.on_stage[kOwner] << std::endl;
    return hit;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual raw timers and RNG draws");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed);
    arm(mother);
    arm(direct);
    const Hit first = incoming(mother,true),straight = incoming(direct,true);
    CHECK(first == straight,"one of the two original callbacks really consumed its charge before admission");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent first authentic reflection reaches identical real decisions");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"original aftermath and copied separate callbacks are materialized");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto replaced = incoming(*sibling,false,true);
    CHECK(other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp(),"real switching invalidates the old epoch without wounding the old caster");
    const Exact switched(other);
    parked.matches(root,"actual switch and incoming damage leave source unchanged");
    parked.matches(replay,"actual independent replacement cannot consume the replay's callbacks");
    const Hit second = incoming(*fork,true);
    CHECK(second.raw == replaced.raw && cursor(replay) == cursor(other),"same natural red; only the actual protected roster slot reflects it");
    parked.matches(direct.context(),"replay spending a charge cannot advance independent play");
    CHECK(second == incoming(direct,true),"independent real second charge yields identical reflection");
    const Exact spent(replay);
    spent.matches(direct.context(),"both genuine callbacks are now exhausted");
    std::string error;
    auto nested = fork->clone(error);
    CHECK(nested && error.empty(),"a real exhausted decision also admits a nested clone: " << error);
    spent.matches(nested->context(),"nested admission retains genuinely exhausted callback state");
    const auto unprotected = incoming(*nested,false);
    CHECK(unprotected == incoming(direct,false),"the nested clone cannot resurrect either actual spent mutable counter");
    Exact(direct.context()).matches(nested->context(),"exact matched ordinary continuation after genuine exhaustion");
    spent.matches(replay,"real nested input does not advance its exhausted parent");
    switched.matches(other,"real nested input does not advance the alternate roster slot");
    parked.matches(root,"real replay inputs did not advance the original decision");
    auto late = mother.clone();
    CHECK(second == incoming(*late,true),"late clone really still has the original charge; branch copies did not consume a shared closure");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
