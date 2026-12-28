// Use the existing audited default FLOOR stage, not a new pipeline entry.
// Authentic 13687 and 16864 keep their distinct native minimum red values.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kLow = 13687, kHigh = 16864, kBasic = 10037, kHalf = 21790, kWard = 21509;
constexpr int kMax = 7000;

std::array<SeerRobot,2> fixture(int attack=75,bool second=false) {
    const auto owner = scenario::make_pet(1,"floor caster",{kLow,kHigh,kBasic,kBasic,kBasic},200,attack,6700);
    const auto moves = std::array{kHalf,kWard,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"floor target",moves,second ? 250 : 140,180,kMax);
    const auto reserve = scenario::make_pet(3,"floor reserve",moves,140,180,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

struct Hit { int roll,raw,red,lift; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,int slot,bool swap=false,int defense=0) {
    const auto& ctx = game.context();
    const auto& strike = pet(ctx,kOwner).skills[slot];
    const int target = swap ? 1 : ctx.on_stage[kFoe];
    const auto& target_pet = ctx.seerRobot[kFoe].elfPets[target];
    const auto& prior = pet(ctx,kFoe);
    const auto& guard = prior.skills[defense == 2 ? 1 : 0];
    const int old_hp = prior.hp(), hp = target_pet.hp(), pp = strike.pp, guard_pp = guard.pp, round = ctx.roundCount;
    const int floor = slot == 0 ? 150 : slot == 1 ? 300 : 0;
    if (slot < 2) {
        check_native(strike,447,{floor});
        CHECK(strike.id == (slot == 0 ? kLow : kHigh) && strike.type == SkillType::Physical && strike.power == 150 && strike.maxPP == 5 &&
                  strike.accuracy == 95 && !strike.must_hit && strike.priority == 0 && strike.critical_strike_rate == 0.0f && strike.carryEffects.empty(),
              "real full floor carriers preserve matching natural hit behavior but distinct original minimums");
    } else {
        CHECK(strike.id == kBasic && strike.must_hit && strike.maxPP == 20 && strike.effectBranches().empty(),"real ordinary control has no inherent floor");
    }
    if (defense == 1) check_native(guard,127,{100,3});
    if (defense == 2) check_native(guard,170,{8});
    SbsRng witness(ctx.rng());
    const int roll = strike.must_hit ? -1 : witness.next()%100;
    const bool hits = roll < strike.accuracy;
    if (hits) witness.next();
    const auto from = ctx.tape_.samples().size();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : defense ? Action::SelectSkill : Action::Skip,swap ? 1 : defense == 2 ? 1 : 0);
    fresh_decision(ctx);
    const int raw = ctx.ws.raw_attack_damage[kOwner];
    const int pre_floor = defense == 1 ? ctx.ws.guard_detect_damage[kFoe]/2 : raw;
    const int would_land = hits ? std::max(pre_floor,floor) : 0;
    const int red = defense == 2 ? 0 : would_land;
    CHECK(ctx.ws.damage_floor[kOwner] == (hits ? floor : 0) && hp-target_pet.hp() == red && (raw > 0) == hits &&
              ctx.roundCount == round+1 && ctx.on_stage[kFoe] == target && strike.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual original floor acts on real red only when hit, with exact finite PP and unforced draws");
    if (defense) CHECK(guard.pp == guard_pp-1 && ctx.is_second_mover(kOwner) && (defense != 1 || ctx.ws.damage_reduce_mul[kFoe][0] == 50),
                       "genuine earlier defensive move establishes real mitigation or blocking without editing red flow");
    if (swap) CHECK(prior.hp() == old_hp && ctx.on_stage[kFoe] == 1,"real replacement changed only its own target HP");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == (defense == 2 ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE) &&
               e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == would_land;
    }),int(hits),"true normal red or real later damage block retains exact original floor-adjusted amount");
    std::cout << "447: move=" << strike.id << " roll=" << roll << " raw=" << raw << " pre-floor=" << pre_floor
              << " red=" << red << " floor=" << floor << " defense=" << defense << std::endl;
    return {roll,raw,red,red > 0 ? red-pre_floor : 0};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), half(fixture(150,true),1234u),
        warded(fixture(75,true),1234u), high(fixture(400),1234u), missed(fixture(),14u);
    const auto first = strike(mother,0), independent = strike(direct,0);
    const auto mitigated = strike(half,0,false,1), blocked = strike(warded,0,false,2), natural = strike(high,0), miss = strike(missed,0);
    CHECK(first == independent && first.raw < 150 && first.red == 150 && mitigated.raw > 150 && mitigated.red == 150 && mitigated.lift > 0 &&
              blocked.raw == first.raw && blocked.red == 0 && natural.raw > 150 && natural.red == natural.raw && miss.roll == 98 && miss.red == 0,
          "actual floor lifts low and separately mitigated red, does not cap truly high red, and cannot bypass a true later block or natural miss");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original first landing preserves actual lifted damage and current floor");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kMax-first.raw-first.lift,"447 clone retains the actual added red from the original floor");
    CHECK_EQ(replay.ws.damage_floor[kOwner],150,"clone also retains actual copied workspace floor at the parked decision");
    parked.matches(replay,"original lifted red, workspace view, finite PP and tape survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto alternative = strike(*sibling,0,true);
    CHECK(alternative.raw > 0 && alternative.red == 150 && alternative.lift > 0,"actual replacement receives a separate genuine floor-adjusted attack");
    const Exact alternate(other);
    for (int slot : {1,2,0}) {
        const Exact before(direct.context());
        const auto actual = strike(*fork,slot);
        if (slot == 1) CHECK(actual.red == 300 && actual.roll == alternative.roll && actual.raw == alternative.raw,
                             "same actual unmodified red and natural draw isolate the distinct minimum of the genuine alternate move");
        if (slot == 2) CHECK(actual.red == actual.raw && actual.red < 150,"actual ordinary next attack does not inherit an earlier floor");
        before.matches(direct.context(),"real repeated floor use cannot advance independent combat");
        CHECK(actual == strike(direct,slot),"matched complete original choices reproduce exact actual red");
        Exact(direct.context()).matches(replay,"real HP, PP, stages, raw timers, buckets, RNG and tape match through continued combat");
        parked.matches(root,"reused floor cannot advance the original HP debit");
        alternate.matches(other,"actual replacement outcome stays isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
