// Real 37456 [38:50] reduces actual maximum HP before ordinary attack damage.
// Heal and switch use genuine inputs to distinguish roster cap from current HP.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 37456, kHeal = 20309, kBasic = 10037;
constexpr int kMax = 6000, kAlternate = 7000, kCut = 50;
constexpr unsigned kSeed = 1234u, kMissSeed = 14u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"cap caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,430,7500);
    const auto foe = scenario::make_pet(2,"cap target",{kHeal,kBasic,kBasic,kBasic,kBasic},150,150,kMax);
    const auto reserve = scenario::make_pet(3,"cap reserve",{kHeal,kBasic,kBasic,kBasic,kBasic},150,150,kAlternate);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int max_hp(const ElfPet& elf) { return elf.numericalBase[NumericalPropertyIndex::HP]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,Action foe,int slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,0);
    submit(game,kFoe,foe,slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real inputs complete exactly one round");
}

int hit(auto& game,bool lands,bool swap=false) {
    const auto& ctx = game.context();
    const int target = swap ? 1 : ctx.on_stage[kFoe];
    const auto& elf = ctx.seerRobot[kFoe].elfPets[target];
    const auto& carrier = pet(ctx,kOwner).skills[0];
    check_native(carrier,38,{kCut});
    CHECK(carrier.id == kMove && carrier.type == SkillType::Physical && carrier.power == 50 &&
              carrier.accuracy == 95 && !carrier.must_hit && carrier.priority == 0 && carrier.maxPP == 10 &&
              carrier.critical_strike_rate == 0.0f && carrier.carryEffects.empty(),
          "keep the actual attack's natural hit check, finite PP and full original effect");
    const int limit = max_hp(elf), hp = elf.hp(), pp = carrier.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int roll = witness.next() % 100;
    CHECK((roll < carrier.accuracy) == lands,"the original hit or miss is not forced");
    if (lands) (void)witness.next();
    turn(game,Action::SelectSkill,swap ? Action::ChoosePet : Action::Skip,target);
    CHECK(ctx.on_stage[kFoe] == target && carrier.pp == pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "original PP is spent once and only the real impact draws variance");
    const int red = lands ? ctx.ws.raw_attack_damage[kOwner] : 0;
    if (lands) CHECK(red > kCut,"genuine red leaves more than the next cap cut missing");
    CHECK_EQ(max_hp(elf),limit-(lands ? kCut : 0),"only a true 37456 hit reduces the original target cap");
    CHECK_EQ(elf.hp(),std::min(hp,max_hp(elf))-red,"HP clamp only applies above the new actual cap; red is separate");
    CHECK_EQ(count_events(ctx,from,[&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),int(lands),"ordinary red appears on the real event tape independently of the direct cap clamp");
    std::cout << "38: target=" << target << " roll=" << roll << " cap=" << limit << "->" << max_hp(elf)
              << " starting HP=" << hp << " red=" << red << " ending HP=" << elf.hp() << std::endl;
    return red;
}

void refill(auto& game) {
    const auto& ctx = game.context();
    const auto& elf = pet(ctx,kFoe);
    const auto& heal = elf.skills[0];
    check_native(heal,43,{3});
    const int missing = max_hp(elf)-elf.hp(), pp = heal.pp;
    const auto rng = cursor(ctx);
    CHECK(missing > 0 && missing < max_hp(elf)/3,"the real target can refill to its lowered ceiling");
    turn(game,Action::Skip,Action::SelectSkill);
    CHECK(heal.pp == pp-1 && cursor(ctx) == rng && elf.hp() == kMax-2*kCut &&
              ctx.ws.last_heal_amount[kFoe] == missing,
          "38 copied lowered roster ceiling caps the target's genuine later recovery");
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
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), miss(fixture(),kMissSeed);
    const int opening = hit(mother,true);
    CHECK_EQ(hit(direct,true),opening,"same seed and original target give the same genuine opening red");
    hit(miss,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real scene has the same lowered cap and clamped HP");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(max_hp(pet(replay,kFoe)),kMax-kCut,"38 clone retains the actual lowered roster maximum HP");
    CHECK_EQ(pet(replay,kFoe).hp(),kMax-kCut-opening,"current HP includes the clamp and real attack independently");
    parked.matches(replay,"the legally copied real cap is present before replay inputs");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int alternate_hit = hit(*sibling,true,true);
    CHECK(other.on_stage[kFoe] == 1 && max_hp(pet(other,kFoe)) == kAlternate-kCut &&
              max_hp(other.seerRobot[kFoe].elfPets[0]) == kMax-kCut &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "genuine switch applies the next cut only to the actual replacement roster slot");
    const Exact alternate(other);
    const int repeated = hit(*fork,true);
    parked.matches(direct.context(),"real replay hit cannot advance independent play");
    CHECK_EQ(hit(direct,true),repeated,"matching real replay hits a wounded target without over-cap clamp");
    CHECK(repeated == alternate_hit && cursor(replay) == cursor(other),"same real roll with different active target slot");
    Exact(direct.context()).matches(replay,"matching live hit reproduces caps, HP, finite PP, raw timers, RNG and tape");
    refill(*fork);
    refill(direct);
    Exact(direct.context()).matches(replay,"matching genuine heal is capped at the now twice lowered max");
    parked.matches(root,"the source's original cap and true wound stayed parked");
    alternate.matches(other,"the sibling's actual replacement cap and tape stayed parked");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
