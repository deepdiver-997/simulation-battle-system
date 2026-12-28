// Complete 19982 retains its independent 514 damage; 30066 shares only the transfer heal.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1025, kFull = 19982, kSolo = 30066;
constexpr int kGain = 20043, kWound = 28849, kBasic = 10037, kMax = 7200, kTarget = 14000;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual transfer heal caster",{kFull,kSolo,kBasic,kBasic,kBasic},215,220,kMax);
    const auto bar = std::array{kGain,kWound,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"original previous Special Attack donor",bar,155,180,kTarget);
    const auto reserve = scenario::make_pet(2,"genuinely fresh target with no boosts or prior damage",bar,155,180,kTarget);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void prepare(auto& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    if (slot == 0) check_native(move,4,{2,100,1});
    else check_native(move,28,{2});
    CHECK(move.id == (slot == 0 ? kGain : kWound) && move.must_hit && move.maxPP > 0,
          "genuine donor and opening wound retain their unchanged native slots");
    const int self = pet(ctx,kOwner).hp(), pp = move.pp, stage = ctx.ability_levels[kFoe][2];
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && self-pet(ctx,kOwner).hp() == (slot == 1 ? kMax/2 : 0) &&
              ctx.ability_levels[kFoe][2]-stage == int(slot == 0) && rng == cursor(ctx),
          "native previous action pays real PP and either actually wounds or supplies a separate positive stage");
}

struct Hit { int ticket,red,pink,heal; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,int expected_heal,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(move.id == kFull && move.type == SkillType::Special && move.power == 85 && move.accuracy == 100 &&
                  !move.must_hit && move.priority == 3 && move.maxPP == 20 && hit.size() == 2 &&
                  hit[0].effect.id == kEffect && hit[1].effect.id == 514 &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,3}) &&
                  hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,25}) &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),
              "complete original co-carrier keeps both native branches, ordinary hit die, priority and PP");
    } else if (slot == 1) {
        check_native(move,kEffect,{3});
        CHECK(move.id == kSolo && move.type == SkillType::Physical && move.power == 85 && move.accuracy == 100 &&
                  !move.must_hit && move.priority == 3 && move.maxPP == 10,"real other carrier has no independent percentage damage branch");
    } else CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"actual ordinary attack has no transferable boost window");
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const int self = pet(ctx,kOwner).hp(), old_hp = old.hp(), hp = target.hp(), pp = move.pp;
    const int own_stage = ctx.ability_levels[kOwner][2], foe_stage = ctx.ability_levels[kFoe][2];
    const bool transferred = slot < 2 && !swap && foe_stage > 0;
    const int pink = slot == 0 ? (kTarget-hp)/4 : 0;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    const int ticket = move.must_hit ? -1 : rng.next()%100;
    rng.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int red = hp-target.hp()-pink, actual_heal = pet(ctx,kOwner).hp()-self;
    CHECK_EQ(actual_heal,expected_heal,"1025 native transfer restores the exact real one-third heal, capped by missing HP");
    CHECK(red > 0 && pp-move.pp == 1 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()) &&
              ctx.ws.last_heal_amount[kOwner] == actual_heal && ctx.ability_levels[kOwner][2] == own_stage+(transferred ? foe_stage : 0) &&
              ctx.ability_levels[kFoe][2] == (transferred || swap ? 0 : foe_stage),
          "normal red, actual stat transfer, HP, and genuine finite skill execution and dice remain independent");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"actual normal-red event is separate from the independent 514 percentage damage");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::PERCENT_VALUE) && e.amount == pink;
    }),int(pink > 0),"actual co-carrier percent uses the real previously missing HP");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == actual_heal;
    }),int(actual_heal > 0),"transfer recovery has a real separate event only for nonzero healing");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp,"true different target leaves the former donor and its HP untouched");
    return {ticket,red,pink,actual_heal};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), no_boost(fixture(),1234u);
    for (auto* game : {&mother,&direct,&no_boost}) {
        prepare(*game,1);
        cast(*game,2,0);
    }
    prepare(mother,0);
    prepare(direct,0);
    const auto initial = cast(mother,0,kMax/3);
    const auto first_reference = cast(direct,0,kMax/3);
    const auto no_heal = cast(no_boost,0,0);
    CHECK(initial == first_reference && initial.pink > 0 && initial.pink == no_heal.pink && initial.red == no_heal.red,
          "initial red and independent 514 use the same landed attack, while only original transfer raises Special Attack and heals");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independently assembled real transfer, heal and separate pink damage reproduce entire decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kOwner).hp(),kMax/2+initial.heal,"1025 clone retains actual transfer-gated HP recovery");
    parked.matches(replay,"exact actual nondefault original recovery, donor stages, PP and tape survive admission");
    auto sibling = mother.clone();
    prepare(*sibling,0);
    const auto alternate = cast(*sibling,1,0,true);
    const Exact other(sibling->context());
    prepare(direct,0);
    prepare(*fork,0);
    Exact(direct.context()).matches(replay,"separate full donor has genuinely renewed its positive stage in both games");
    for (int slot : {1,2}) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,slot,slot == 1 ? kMax/6 : 0);
        if (slot == 1) CHECK(actual.ticket == alternate.ticket && actual.red == alternate.red && actual.heal > alternate.heal,
                             "the same real physical attack affects both branches; only the original boosted target permits capped healing");
        before.matches(direct.context(),"cloned capped heal does not change independent real replay");
        CHECK(actual == cast(direct,slot,slot == 1 ? kMax/6 : 0),"real single carrier and ordinary alternative replay identically");
        Exact(direct.context()).matches(replay,"real heal, actual stages, finite PP, all buckets, timers and RNG match");
        parked.matches(root,"branch recovery cannot modify parked real original");
        other.matches(sibling->context(),"actual alternative target remains unwounded by any other continuation");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
