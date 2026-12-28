// Whole 31782 retains the real boost-transfer fixed hit and its independent actual red floor.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1261, kFull = 31782, kGain = 20043, kWound = 28849, kBasic = 10037;
constexpr int kMax = 7200, kTarget = 12800;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual boost transfer and red floor caster",{kFull,kBasic,kBasic,kBasic,kBasic},215,72,kMax);
    const auto bar = std::array{kGain,kWound,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"actual original Special Attack donor",bar,150,180,kTarget);
    const auto fresh = scenario::make_pet(2,"real different target without positive stages",bar,150,180,kTarget);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,fresh,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void setup(auto& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    if (slot == 0) check_native(move,4,{2,100,1});
    else check_native(move,28,{2});
    CHECK(move.id == (slot == 0 ? kGain : kWound) && move.must_hit,"actual original native donor or pure wound uses no hit die");
    const int pp = move.pp, hp = pet(ctx,kOwner).hp(), stage = ctx.ability_levels[kFoe][2];
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && hp-pet(ctx,kOwner).hp() == (slot == 1 ? kMax/2 : 0) &&
              ctx.ability_levels[kFoe][2]-stage == int(slot == 0) && cursor(ctx) == rng,
          "independent authentic previous actions create real stage and actual prior HP loss at their own finite PP");
}

struct Hit { int ticket,red,fixed; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool swap=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == kEffect && hit[1].effect.id == 447 &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,300}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,280}) &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect) &&
                  move.id == kFull && move.type == SkillType::Physical && move.power == 85 && move.priority == 3 &&
                  move.accuracy == 95 && !move.must_hit && move.maxPP == 20,"full original carrier retains real threshold co-carrier and defined native hit, priority and PP");
    } else CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"different original ordinary follow-up has no fixed, floor or transfer");
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const bool drains = slot == 0 && !swap && !miss && ctx.ability_levels[kFoe][2] > 0;
    const int self = pet(ctx,kOwner).hp(), target_hp = target.hp(), old_hp = old.hp(), pp = move.pp;
    const int own_stage = ctx.ability_levels[kOwner][2], foe_stage = ctx.ability_levels[kFoe][2];
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    const int ticket = move.must_hit ? -1 : rng.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"genuine accuracy uses true original natural ticket");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int fixed = drains ? 300 : 0, red = target_hp-target.hp()-fixed;
    CHECK((red > 0) == !miss && self == pet(ctx,kOwner).hp() && pp-move.pp == 1 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()) &&
              ctx.ability_levels[kOwner][2] == own_stage+(drains ? foe_stage : 0) && ctx.ability_levels[kFoe][2] == (drains || swap ? 0 : foe_stage),
          "authentic transfer gate, pure fixed without healing, real red and finite PP are independently measured");
    if (slot == 0 && !miss) CHECK(red == 280 && ctx.ws.raw_attack_damage[kOwner] < red,
                                 "actual original separate red floor lifts real raw red to 280 regardless of transfer");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == -1 && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == fixed;
    }),int(drains),"native independent fixed loss has its original no-actor event");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 1;
    }),int(drains),"real positive transfer has its distinct original event");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp,"actual fresh target cannot alter previously used other target's HP");
    return {ticket,red,fixed};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG match");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), miss(fixture(),14u), empty(fixture(),1234u);
    for (auto* g : {&mother,&direct,&miss}) {
        setup(*g,1);
        setup(*g,0);
    }
    setup(empty,1);
    const auto original = cast(mother,0), ref = cast(direct,0), no_stage = cast(empty,0), missed = cast(miss,0,false,true);
    CHECK(original == ref && original.fixed == 300 && original.red == 280 && no_stage.red == 280 && no_stage.fixed == 0 && missed.ticket == 98,
          "real originally boosted target pays independent fixed, empty does not, and true miss produces no original transfer");
    const auto& root = mother.context();
    const int hp = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"real separate earlier action, native transfer and both damage channels independently match");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),hp,"1261 clone retains the actual original transfer-gated fixed debit");
    parked.matches(replay,"actual original fixed, red and typed level changes survive admission exactly");
    auto sibling = mother.clone();
    setup(*sibling,0);
    const auto alternative = cast(*sibling,0,true);
    CHECK(alternative.red == 280 && alternative.fixed == 0,"actual new unboosted target allows the original red floor but not fixed transfer damage");
    const Exact other(sibling->context());
    setup(*fork,0);
    setup(direct,0);
    Exact(direct.context()).matches(replay,"original native donor genuinely renews positive stage in both continuations");
    for (int slot : {0,1}) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,slot);
        if (slot == 0) CHECK(actual.ticket == alternative.ticket && actual.red == alternative.red && actual.fixed == 300,
                             "same real attack ticket and final red differ only in actual native transfer-gated fixed loss");
        before.matches(direct.context(),"real cloned renewed transfer cannot advance native independent replay");
        CHECK(actual == cast(direct,slot),"actual renewed native positive stage and different selected attack match");
        Exact(direct.context()).matches(replay,"real HP, finite PP, stages, raw timers, buckets, RNG and tape match");
        parked.matches(root,"actual copied renewed transfer cannot change parked original decision");
        other.matches(sibling->context(),"genuine alternate target remains independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
