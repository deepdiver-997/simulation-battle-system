// Real 28836 [1305:100,100] counts an actual occupied six-slot roster.
// Genuine defeat drives one fixed hit and one fewer source of recovery.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 28836, kBasic = 10037, kMax = 6100, kFoeMax = 7200;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(bool lethal) {
    const std::array<int,5> moves{kMove,kBasic,kBasic,kBasic,kBasic};
    const auto lead = scenario::make_pet(1,"lineup lead",moves,200,180,lethal ? 200 : kMax);
    const auto caster = scenario::make_pet(2,"lineup count caster",moves,200,200,kMax);
    const auto reserve = scenario::make_pet(3,"lineup count reserve",moves,200,190,kMax);
    const auto back_a = scenario::make_pet(4,"lineup back A",moves,170,180,6000);
    const auto back_b = scenario::make_pet(5,"lineup back B",moves,180,180,6200);
    const auto back_c = scenario::make_pet(6,"lineup back C",moves,190,180,6400);
    const auto foe = scenario::make_pet(7,"lineup count attacker",{kBasic,kBasic,kBasic,kBasic,kBasic},140,1500,kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({lead,caster,reserve,back_a,back_b,back_c}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe=Action::Skip) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real choices advance one legal round");
}

void lineup(const BattleContext& ctx,bool defeated) {
    for (int i=0; i<6; ++i) {
        const auto& elf = ctx.seerRobot[kOwner].elfPets[i];
        CHECK(elf.numericalBase[NumericalPropertyIndex::HP] > 0 && !ctx.is_vanished(kOwner,i),
              "all six actual original slots are occupied and nonvanished");
        CHECK_EQ(elf.hp() == 0,defeated && i == 0,"only the truly defeated leading pet is dead");
    }
}

void prepare(Source& game,bool lethal) {
    const auto& ctx = game.context();
    lineup(ctx,false);
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,0);
    if (lethal) {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.current_player_id_ == kOwner &&
                  ctx.on_stage[kOwner] == 0 && ctx.is_death_registered(kOwner,0) && ctx.last_damage_actor[kOwner][0] == kFoe,
              "actual red defeat leads the original caster roster to a true forced choice");
        submit(game,kOwner,Action::ChoosePet,1);
        fresh_decision(ctx);
        turn(game,Action::Skip,0);
    } else {
        fresh_decision(ctx);
        turn(game,Action::ChoosePet,1);
    }
    CHECK(ctx.on_stage[kOwner] == 1 && ctx.rng().draw_count() == draws+1 && pet(ctx,kOwner).hp() == kMax,
          "the actual forced or voluntary replacement reaches the same new active slot without rerolling");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_OPPONENT_DEFEATED && e.actor == kFoe && e.target == kOwner && e.slot == 0 &&
               e.cause == int(DefeatCause::DAMAGE);
    }),int(lethal),"real normal damage actually created the distinct roster death case");
    lineup(ctx,lethal);
}

int wound(auto& game,bool swap=false) {
    const auto& ctx = game.context();
    const auto& old = pet(ctx,kOwner);
    const int old_hp = old.hp();
    const auto& target = swap ? ctx.seerRobot[kOwner].elfPets[2] : old;
    const int hp = target.hp(), pp = pet(ctx,kFoe).skills[0].pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,swap ? Action::ChoosePet : Action::Skip,swap ? 2 : 0,Action::SelectSkill);
    const int damage = hp-target.hp();
    CHECK(damage > 600 && target.hp() > 0 && ctx.ws.raw_attack_damage[kFoe] == damage &&
              pet(ctx,kFoe).skills[0].pp == pp-1 && ctx.rng().draw_count() == draws+1,
          "actual incoming red leaves room for either original full roster recovery");
    if (swap) CHECK(ctx.on_stage[kOwner] == 2 && old.hp() == old_hp,"genuine reserve receives red while original caster stays intact");
    return damage;
}

struct Result { int healed, fixed; bool operator==(const Result&) const = default; };

Result cast(auto& game,bool defeated) {
    const auto& ctx = game.context();
    lineup(ctx,defeated);
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,1305,{100,100});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 95 && move.must_hit && move.priority == 0 &&
              move.maxPP == 10 && move.carryEffects.empty(),"use the real original 28836 including finite PP and native effectiveness");
    const int hp = pet(ctx,kOwner).hp(), target_hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    CHECK(kMax-hp >= 600,"both original results fit the actual missing HP without capping");
    turn(game,Action::SelectSkill,0);
    const Result result{pet(ctx,kOwner).hp()-hp,target_hp-pet(ctx,kFoe).hp()};
    CHECK(move.pp == pp-1 && cursor(ctx) == rng && result.healed == (defeated ? 500 : 600) &&
              result.fixed == (defeated ? 100 : 0),"only occupied living and genuinely defeated slots determine the two exact actual outcomes");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == result.healed;
    }),1,"actual roster-based healing emits a distinct genuine restoration");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.target == kFoe && e.amount == 100 && e.damage_kind == int(DamageKind::FIXED);
    }),int(defeated),"only an actual death yields the original fixed damage event");
    std::cout << "1305: slot=" << ctx.on_stage[kOwner] << " defeated=" << defeated << " heal=" << result.healed
              << " fixed=" << result.fixed << std::endl;
    return result;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(true),kSeed), direct(fixture(true),kSeed), alive(fixture(false),kSeed);
    prepare(mother,true);
    prepare(direct,true);
    prepare(alive,false);
    const int wounded = wound(mother), same = wound(direct), all_alive = wound(alive);
    CHECK(wounded == same && wounded == all_alive && cursor(mother.context()) == cursor(alive.context()),
          "same true second attack creates the same missing HP on original replacement in both roster cases");
    const auto first = cast(mother,true);
    CHECK(first == cast(direct,true) && cast(alive,false) != first,"actual roster death gives the alternate real heal/fixed pair");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual defeat, replacement and dual effect reproduce full state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kFoeMax-first.fixed,"1305 clone retains the actual fixed debit for one genuine dead slot");
    lineup(replay,true);
    parked.matches(replay,"actual fixed damage, separate heal, PP, roster death, timers and full tape survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    wound(*sibling,true);
    CHECK(first == cast(*sibling,true),"a genuinely different active caster still uses the same actual roster death count");
    const Exact alternate(other);
    const int replay_red = wound(*fork);
    parked.matches(direct.context(),"real replay red cannot advance the independent source");
    const int straight_red = wound(direct);
    CHECK_EQ(replay_red,straight_red,"actual replay red and the independent wound match");
    Exact(direct.context()).matches(replay,"genuine continued wounds keep the roster and state exact");
    const auto next = cast(*fork,true), straight = cast(direct,true);
    CHECK(next == straight && next == first,"an actual repeated cast reproduces the same roster-derived pair");
    Exact(direct.context()).matches(replay,"matching HP, PP, stages, raw timers, timing buckets, RNG and tape");
    parked.matches(root,"continued actual effects cannot change the source heal, fixed or death");
    alternate.matches(other,"continued actual effects do not touch the isolated alternate caster");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
