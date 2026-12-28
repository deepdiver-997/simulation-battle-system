// Real 13904 and 15969 take their original percentages of the target's
// stored Defense, independently of its HP, actual stages and red formula.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kLow = 13904, kHigh = 15969, kBasic = 10037, kBoost = 20052, kWard = 21509;
constexpr int kMax = 7000, kDefense = 125, kReserve = 327;
constexpr auto kDef = NumericalPropertyIndex::DEFENSE;

std::array<SeerRobot,2> fixture(bool ward_first=false) {
    const auto owner = scenario::make_pet(1,"Defense basis caster",{kLow,kHigh,kBasic,kBasic,kBasic},200,220,6800);
    const auto targets = std::array{kBoost,kWard,kBasic,kBasic,kBasic};
    auto foe = scenario::make_pet(2,"Defense basis target",targets,ward_first ? 250 : 140,180,kMax);
    auto reserve = scenario::make_pet(3,"Defense basis reserve",targets,140,180,kMax);
    foe.numericalBase[kDef] = foe.numericalProperties[kDef] = kDefense;
    reserve.numericalBase[kDef] = reserve.numericalProperties[kDef] = kReserve;
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual legal actions advance one original round");
}

struct Hit { int roll,def,raw,red,pink; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool swap=false,bool block=false) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[slot];
    const auto& original = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : original;
    const int pct = slot == 0 ? 20 : 40;
    check_native(own,459,{pct});
    if (block) check_native(original.skills[1],170,{8});
    CHECK(own.id == (slot == 0 ? kLow : kHigh) && own.type == SkillType::Physical && own.power == 150 &&
              own.accuracy == 95 && !own.must_hit && own.priority == 0 && own.maxPP == 5 && own.carryEffects.empty(),
          "real same-power carriers retain original distinct percentages, natural hit and finite PP");
    const int basis = target.numericalProperties[kDef], hp = target.hp(), prior = original.hp(), pp = own.pp;
    const auto from = ctx.tape_.samples().size();
    CHECK(basis == (swap ? kReserve : kDefense),"actual distinct stored Defense is visible independently of the runtime stage view");
    SbsRng witness(ctx.rng());
    const int roll = witness.next()%100;
    const bool hit = roll < own.accuracy;
    if (hit) witness.next();
    turn(game,Action::SelectSkill,slot,swap ? Action::ChoosePet : block ? Action::SelectSkill : Action::Skip,int(swap || block));
    const int raw = ctx.ws.raw_attack_damage[kOwner], declared = hit ? basis*pct/100 : 0;
    const int red = block ? 0 : raw, pink = block ? 0 : declared;
    CHECK(own.pp == pp-1 && hp-target.hp() == pink+red && target.numericalProperties[kDef] == basis &&
              (raw > 0) == hit && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual stored panel Defense yields exact separate pink and original raw red without changing Defense or finite PP");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && original.hp() == prior,"true separate reserve received the actual independently calculated mixed damage");
    std::vector<int> sequence;
    count_events(ctx,from,[&](const auto& e) {
        if (e.actor != kOwner || e.target != kFoe || e.type != (block ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE)) return false;
        if (e.damage_kind == int(block ? DamageKind::PERCENT : DamageKind::PERCENT_VALUE)) {
            CHECK_EQ(e.amount,declared,"physical early Defense-based percent event or genuine immunity matches exact base amount");
        } else CHECK(e.damage_kind == int(DamageKind::NORMAL) && e.amount == raw,"real normal red is a separate later event");
        sequence.push_back(e.damage_kind);
        return false;
    });
    const std::vector<int> expected = hit ? std::vector{int(block ? DamageKind::PERCENT : DamageKind::PERCENT_VALUE),int(DamageKind::NORMAL)} : std::vector<int>{};
    CHECK(sequence == expected,"real Defense-based percent precedes red; an original natural miss emits neither");
    std::cout << "459: skill=" << own.id << " roll=" << roll << " Defense=" << basis << " red=" << red << " pink=" << pink << std::endl;
    return {roll,basis,raw,red,pink};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), boosted(fixture(),1234u), blocked(fixture(true),1234u), missed(fixture(),14u);
    check_native(pet(boosted.context(),kFoe).skills[0],4,{int(kDef),100,2});
    turn(boosted,Action::Skip,0,Action::SelectSkill);
    CHECK_EQ(boosted.context().ability_levels[kFoe][int(kDef)],2,"genuine original boost changes the actual Defense stage before the cast");
    const auto first = cast(mother,0), independent = cast(direct,0), stage = cast(boosted,0), ward = cast(blocked,0,false,true), miss = cast(missed,0);
    CHECK(first == independent && first.pink == 25 && stage.pink == first.pink && stage.red < first.red &&
              first.roll == stage.roll && ward.raw == first.raw && ward.pink == 0 && ward.red == 0 && miss.roll == 98 && miss.pink == 0,
          "stored Defense, not a true +2 Defense stage or target HP, sets the actual pink; true immunity and natural miss separate original outputs");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"original real Defense debit and red agree independently at the legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kMax-first.red-first.pink,"459 clone retains the actual Defense-scaled pink HP loss");
    parked.matches(replay,"original non-default Defense-scaled HP and true finite PP survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto replacement = cast(*sibling,1,true);
    CHECK(replacement.pink == kReserve*40/100 && replacement.def == kReserve,"true reserve uses its independent Defense basis with integer truncation");
    const Exact alternate(other);
    for (int slot : {1,0}) {
        const Exact before(direct.context());
        const auto hit = cast(*fork,slot);
        if (slot == 1) CHECK(hit.pink == 50 && hit.roll == replacement.roll && cursor(replay) == cursor(other),"same actual draws isolate a real Defense basis change in different legal branches");
        before.matches(direct.context(),"actual copy cannot advance independent original battle");
        const auto control = cast(direct,slot);
        CHECK(hit == control,"identical legitimate attacks match exact queried Defense, red and pink");
        Exact(direct.context()).matches(replay,"real HP, PP, stages, raw timers, buckets, RNG and tape agree");
        parked.matches(root,"real later attacks leave parked original target independent");
        alternate.matches(other,"the real different Defense branch remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
