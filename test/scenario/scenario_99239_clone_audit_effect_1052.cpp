// Real 30852 [1052,843] cleans an existing enemy boost then raises five of
// the caster's stages. The genuine priority co-carrier still executes.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 30852, kBoost = 20010, kBasic = 10037;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const std::array<int,5> moves{kMove,kBasic,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"clear gain caster",moves,200,200,6600);
    const auto reserve = scenario::make_pet(2,"clear gain reserve",moves,200,200,6600);
    const auto foe = scenario::make_pet(3,"clear gain target",{kBoost,kBasic,kBasic,kBasic,kBasic},140,210,6800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual selected skills reach a full next decision");
}

void stages(const BattleContext& ctx,int amount) {
    for (int i=0; i<5; ++i) CHECK_EQ(ctx.ability_levels[kOwner][i],amount,"genuine 1052 grants the five intended dimensions");
    CHECK_EQ(ctx.ability_levels[kOwner][5],0,"genuine 1052 never modifies Accuracy");
}

void raise(auto& game,bool buff) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,4,{0,100,2});
    const int pp = move.pp;
    const auto rng = cursor(ctx);
    turn(game,Action::Skip,0,buff ? Action::SelectSkill : Action::Skip);
    CHECK(move.id == kBoost && move.must_hit && move.pp == pp-int(buff) && cursor(ctx) == rng &&
              ctx.ability_levels[kFoe][0] == (buff ? 2 : 0),"true original buff sets the nondefault upcoming clear gate with no RNG");
}

struct Hit { int accuracy, first_variance, red; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int prior,bool clears) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kOwner).skills[0];
    const auto& hit = skill.effectBranches().at(SkillExecResult::HIT);
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.accuracy == 100 && !skill.must_hit && skill.priority == 3 &&
              skill.power == 85 && skill.maxPP == 20 && skill.critical_strike_rate == 0.0f && skill.carryEffects.empty() &&
              hit.size() == 2,"whole original skill keeps +3 priority, natural accuracy, finite PP and its full original branches");
    const std::array ids {1052,843};
    const std::array args {std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,2,1}};
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && !Skills::is_parsed_unit_effect(e),"preserve the real owner, target and both original DB parameter groups");
    }
    CHECK_EQ(ctx.ability_levels[kFoe][0],clears ? 2 : 0,"actual pre-attack stages determine the clear gate");
    const int hp = pet(ctx,kFoe).hp(), pp = skill.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100, variance = 217+witness.next()%39;
    turn(game,Action::SelectSkill,0);
    stages(ctx,prior+int(clears));
    CHECK_EQ(ctx.ability_levels[kFoe][0],0,"authentic opposing Attack boost was removed if present");
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(skill.pp == pp-1 && red == ctx.ws.raw_attack_damage[kOwner] && red > 0 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"original physical outcome costs finite PP, accuracy and one real variance");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_REMOVED && e.actor == kOwner && e.target == kFoe && e.amount == 1;
    }),int(clears),"genuine successful clear emits its attributed removal event exactly once");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index >= 0 && e.stat_index < 5 && e.level_delta == 1;
    }),clears ? 5 : 0,"five actual increments occur only after the attributed real clear");
    std::cout << "1052: prior=" << prior << " clear=" << clears << " accuracy=" << accuracy << " variance=" << variance << " red=" << red << std::endl;
    return {accuracy,variance,red};
}

int impact(auto& game) {
    const auto& ctx = game.context();
    const int hp = pet(ctx,kFoe).hp();
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,1);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(red > 0 && ctx.ws.raw_attack_damage[kOwner] == red && ctx.rng().draw_count() == draws+1,
          "actual following physical hit uses the surviving Attack stage and genuine red variance");
    CHECK(pet(ctx,kOwner).skills[1].id == kBasic && pet(ctx,kOwner).skills[1].priority == 0 &&
              ctx.ws.preemptive_level[kOwner] == 4,
          "actual zero-base 10037 sees the existing carried +3 selection and original 843 +1 together");
    return red;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and exact RNG draws differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), plain(fixture(),kSeed);
    for (auto* game : {&mother,&direct,&plain}) raise(*game,game != &plain);
    const auto first = cast(mother,0,true), unmodified = cast(plain,0,false);
    CHECK(first == cast(direct,0,true) && first.accuracy == unmodified.accuracy && first.first_variance == unmodified.first_variance &&
              first.red > unmodified.red && cursor(mother.context()) == cursor(plain.context()),
          "actual clear grants Special Attack before red, with the same genuine accuracy and variance as the empty-target gate");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real cast agrees on stages, exact red and the active priority co-carrier");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"actual gained Attack and remaining original priority window are copied");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1,Action::SelectSkill,1);
    CHECK(other.on_stage[kOwner] == 1 && pet(other,kOwner).hp() < 6600 && other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp(),
          "the genuine replacement takes opposing red without touching the original roster slot");
    stages(other,0);
    const Exact alternate(other);
    const int continued = impact(*fork);
    parked.matches(direct.context(),"actual branch hit does not advance direct play");
    const int straight = impact(direct);
    CHECK_EQ(continued,straight,"1052 cloned gained Attack controls the next actual physical red");
    Exact(direct.context()).matches(replay,"following real red and all original durable fields are identical");
    raise(*fork,true);
    raise(direct,true);
    cast(*fork,1,true);
    cast(direct,1,true);
    Exact(direct.context()).matches(replay,"next real clear and co-carrier refresh match exact straight play");
    parked.matches(root,"further true boosts and clears do not affect the source");
    alternate.matches(other,"further true boosts and clears do not advance the isolated switched pet");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
