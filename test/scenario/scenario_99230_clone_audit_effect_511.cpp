// Real 31837 [511:20,2,40] compares natural rolls at 20% and 60% after
// the same genuine red wound creates different real HP ratios.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 31837, kBasic = 10037, kPower = 150;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(bool low_after_hit) {
    const auto owner = scenario::make_pet(1,"power roll caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,200,low_after_hit ? 4200 : 7000);
    const auto foe = scenario::make_pet(2,"power roll target",{kBasic,kBasic,kBasic,kBasic,kBasic},140,5000,6500);
    const auto reserve = scenario::make_pet(3,"power roll reserve",{kBasic,kBasic,kBasic,kBasic,kBasic},140,300,6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real choices advance exactly one round");
}

int wound(Source& game,bool low) {
    const auto& ctx = game.context();
    const auto& elf = pet(ctx,kOwner);
    const int max_hp = elf.numericalBase[NumericalPropertyIndex::HP];
    turn(game,Action::Skip,0,Action::SelectSkill);
    CHECK(elf.hp() > 0 && (elf.hp()*2 < max_hp) == low && elf.hp() < max_hp,
          "genuine same-damage first hit creates the intended health ratio without mutating HP");
    return max_hp-elf.hp();
}

struct Hit { int roll, first_variance, variance, power, red; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool swap=false) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : pet(ctx,kFoe);
    const auto& move = own.skills[slot];
    const int pp = move.pp, hp = target.hp(), max_hp = own.numericalBase[NumericalPropertyIndex::HP];
    const auto from = ctx.tape_.samples().size();
    const bool carrier = slot == 0;
    if (carrier) {
        check_native(move,511,{20,2,40});
        CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == kPower && move.accuracy == 95 &&
                  move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f &&
                  move.carryEffects.empty() && move.effectBranches().size() == 1,
              "complete authentic 31837 preserves all original move flags and finite PP");
    }
    CHECK(move.must_hit,"the original move's must-hit flag doesn't spend an accuracy draw");
    SbsRng witness(ctx.rng());
    const int roll = carrier ? witness.next()%100 : -1;
    const int threshold = carrier ? (own.hp()*2 < max_hp ? 60 : 20) : 0;
    const bool doubled = carrier && roll < threshold;
    const int first_variance = 217+witness.next()%39;
    // A genuine power rewrite reruns the red formula and rolls its real variance again.
    const int variance = doubled ? 217+witness.next()%39 : first_variance;
    turn(game,Action::SelectSkill,slot,swap ? Action::ChoosePet : Action::Skip,swap ? 1 : 0);
    CHECK_EQ(move.pp,pp-1,"the genuine attack consumes one finite PP");
    CHECK_EQ(ctx.rng().draw_count(),witness.draw_count(),"one original chance draw if present, plus real red variances");
    CHECK(ctx.rng().state() == witness.state() && !ctx.crit_happened[kOwner] &&
              ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT,
          "original RNG cursor, no crit and genuine hit");
    const Hit result {roll,first_variance,variance,ctx.ws.skill_power_view[kOwner].value,ctx.ws.raw_attack_damage[kOwner]};
    CHECK_EQ(result.power,move.power*(doubled ? 2 : 1),"the actual power view follows the native unforced chance outcome");
    CHECK(result.red > 0 && target.hp() == hp-result.red,"genuine red damage follows real effective power");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == result.red;
    }),1,"the exact calculated red lands once on the actual target");
    std::cout << "511: roll=" << roll << " threshold=" << threshold << " variance=" << variance
              << " power=" << result.power << " red=" << result.red << std::endl;
    return result;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(true),kSeed), direct(fixture(true),kSeed), high(fixture(false),kSeed);
    const int injury = wound(mother,true);
    CHECK_EQ(wound(direct,true),injury,"real initial wound matches straight play");
    CHECK_EQ(wound(high,false),injury,"same original wound amount leaves other max HP above half");
    const auto boosted = cast(mother,0);
    const auto plain = cast(high,0);
    CHECK(boosted == cast(direct,0) && boosted.roll >= 20 && boosted.roll < 60 && boosted.roll == plain.roll &&
              boosted.first_variance == plain.first_variance && boosted.power == 2*kPower && plain.power == kPower &&
              boosted.red > plain.red && mother.context().rng().draw_count() == high.context().rng().draw_count()+1,
          "same chance sample and initial variance; only low HP reaches the extra real variable-power recalculation");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent battle duplicated the true low-health power roll");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.skill_power_view[kOwner].value,2*kPower,"511 clone preserves the actual naturally doubled power view");
    CHECK_EQ(replay.ws.raw_attack_damage[kOwner],boosted.red,"real landed red retains the actual unforced result");
    parked.matches(replay,"real wounded HP, paid PP, boosted power, RNG and tape are copied");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto switched = cast(*sibling,0,true);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "genuine replacement takes the copied RNG roll without damaging the original roster slot");
    const Exact alternate(other);
    for (const int slot : {0,1}) {
        const Exact before(direct.context());
        const auto result = cast(*fork,slot);
        before.matches(direct.context(),"actual replay leaves the independent battle parked");
        CHECK(result == cast(direct,slot),"matching true choices give matching chance and red outcomes");
        if (slot == 0) CHECK(result == switched && cursor(replay) == cursor(other),"equal real chance rolls are independent across distinct target slots");
        Exact(direct.context()).matches(replay,"matching HP, finite PP, abilities, raw timers, active buckets, RNG and tape");
        parked.matches(root,"continuation cannot mutate the source power view or target HP");
        alternate.matches(other,"continuation cannot mutate the real swapped target");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
