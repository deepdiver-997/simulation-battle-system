// Real 35712 and 33890 carry 1530. Actual DB innate Grass/Fire/Water
// matchups, not the selected attack's type, decide the added true segment.
#include "clone_audit_harness.h"
#include <numerical-calculation/calculation.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kSure = 35712, kNatural = 33890, kWard = 21509, kBasic = 10037;
constexpr int kGrass = 1, kFire = 3, kWater = 2, kMax = 6500;
constexpr unsigned kSeed = 1234u, kMiss = 14u;

std::array<SeerRobot,2> fixture(bool predator=true,bool immune=false) {
    auto owner = scenario::make_pet(1,"grass caster",{kSure,kNatural,kBasic,kBasic,kBasic},200,190,6400);
    auto foe = scenario::make_pet(predator ? 7 : 4,"matchup target",{kWard,kBasic,kBasic,kBasic,kBasic},immune ? 250 : 150,160,kMax);
    auto reserve = scenario::make_pet(5,"water reserve",{kWard,kBasic,kBasic,kBasic,kBasic},150,160,kMax);
    owner.elementalAttributes = {kGrass,0};
    foe.elementalAttributes = {predator ? kFire : kWater,0};
    reserve.elementalAttributes = {kWater,0};
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

struct Hit { int accuracy, variance, raw, red, actual_true; bool operator==(const Hit&) const = default; };

Hit attack(auto& game,int slot,bool predator,bool swap=false,bool immune=false) {
    const auto& ctx = game.context();
    const auto& owner = pet(ctx,kOwner);
    const auto& skill = owner.skills[slot];
    const int target_slot = swap ? 1 : ctx.on_stage[kFoe];
    const auto& victim = ctx.seerRobot[kFoe].elfPets[target_slot];
    const int amount = slot == 0 ? 100 : 200;
    check_native(skill,1530,{amount});
    CHECK(skill.id == (slot == 0 ? kSure : kNatural) && skill.type == SkillType::Physical &&
              skill.power == (slot == 0 ? 140 : 120) && skill.maxPP == (slot == 0 ? 5 : 10) && skill.accuracy == 95 &&
              skill.must_hit == (slot == 0) && skill.priority == 0 && skill.critical_strike_rate == 0.0f && skill.carryEffects.empty(),
          "preserve each complete original carrier, its original hit behavior, move type and finite PP");
    CHECK(owner.elementalAttributes[0] == kGrass && victim.elementalAttributes[0] == (predator ? kFire : kWater) &&
              (Calculation::calculateRestraintMultiples(victim.elementalAttributes.data(),owner.elementalAttributes.data()) > 1.0) == predator,
          "fixed innate types for the actual DB species determine predator independently of the attack's own element");
    if (immune) check_native(victim.skills[0],170,{8});
    const int pp = skill.pp, hp = victim.hp(), round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int roll = skill.must_hit ? -1 : witness.next()%100;
    const bool lands = roll < skill.accuracy;
    const int variance = lands ? 217+witness.next()%39 : -1;
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : (immune ? Action::SelectSkill : Action::Skip),swap ? 1 : 0);
    fresh_decision(ctx);
    const int raw = ctx.ws.raw_attack_damage[kOwner], red = lands && !immune ? raw : 0;
    const int extra = lands && predator ? amount : 0;
    CHECK(ctx.roundCount == round+1 && ctx.on_stage[kFoe] == target_slot && skill.pp == pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && hp-victim.hp() == red+extra &&
              (!lands || raw > 0),"real finite PP and unforced rolls give the real separate red and true HP debits");
    std::vector<DamageKind> kinds;
    count_events(ctx,from,[&](const auto& e) {
        if (e.actor != kOwner || e.target != kFoe) return false;
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == int(DamageKind::TRUE_DMG)) {
            CHECK_EQ(e.amount,extra,"real true damage event agrees with the originally selected carrier amount");
            kinds.push_back(DamageKind::TRUE_DMG);
        } else if (e.type == (immune ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE) && e.damage_kind == int(DamageKind::NORMAL)) {
            CHECK_EQ(e.amount,raw,"actual normal damage or its immunity retains the real independent raw amount");
            kinds.push_back(DamageKind::NORMAL);
        }
        return false;
    });
    std::vector<DamageKind> expected;
    if (extra > 0) expected.push_back(DamageKind::TRUE_DMG);
    if (lands) expected.push_back(DamageKind::NORMAL);
    CHECK(kinds == expected,"actual true segment precedes and bypasses ordinary red immunity; natural misses produce neither");
    std::cout << "1530: move=" << skill.id << " target=" << target_slot << " predator=" << predator << " roll=" << roll
              << " raw=" << raw << " red=" << red << " true=" << extra << std::endl;
    return {roll,variance,raw,red,extra};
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
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), plain(fixture(false),kSeed), warded(fixture(true,true),kSeed), missed(fixture(),kMiss);
    const auto first = attack(mother,0,true), natural_plain = attack(plain,0,false), immune = attack(warded,0,true,false,true);
    const auto miss = attack(missed,1,true);
    CHECK(first == attack(direct,0,true) && first.actual_true == 100 && natural_plain.actual_true == 0 &&
              first.variance == natural_plain.variance && first.raw == immune.raw && immune.red == 0 && immune.actual_true == 100 &&
              miss.accuracy >= 95 && miss.actual_true == 0,
          "the exact original true segment comes only from a landed predator gate, not from red or the move's element");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual predator hit reaches the same legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kMax-first.red-first.actual_true,"1530 clone retains the actual predator true HP debit");
    parked.matches(replay,"actual predator status, true and red outcomes, real PP, RNG and tape reproduce after clone");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto different = attack(*sibling,1,false,true);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "real different innate target takes original red without the true predator segment");
    const Exact alternate(other);
    for (int slot : {1,0}) {
        const Exact before(direct.context());
        const auto actual = attack(*fork,slot,true);
        before.matches(direct.context(),"cloned attack cannot advance straight play");
        CHECK(actual == attack(direct,slot,true),"actual matched use of both original carriers has the same genuine results");
        if (slot == 1) CHECK(actual.accuracy == different.accuracy && actual.variance == different.variance && actual.actual_true == 200 &&
                             cursor(replay) == cursor(other),"two same actual draws only add true against the real inherent predator");
        Exact(direct.context()).matches(replay,"real HP, PP, abilities, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"continued real attacks cannot advance the source target");
        alternate.matches(other,"continued real attacks cannot advance the actual switched target");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
