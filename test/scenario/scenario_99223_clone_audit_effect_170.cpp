// Real 21509 [170:8] first-mover ward and heal. Genuine 19781 [93] supplies
// both fixed and red damage; the two current-round wards cannot leak onward.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0,kFoe = 1,kMove = 21509,kMixed = 19781,kBasic = 10037,kMax = 8000;
constexpr int kHeal = kMax/8,kPink = 250;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(bool fast=true) {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},fast ? 220 : 80,150,kMax);
    const auto reserve = scenario::make_pet(2,"audit reserve",{kMove,kBasic,kBasic,kBasic,kBasic},220,150,kMax);
    const auto foe = scenario::make_pet(3,"mixed hit probe",{kBasic,kMixed,kBasic,kBasic,kBasic},150,2200,7500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action a,int own_slot,Action b,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,a,own_slot);
    submit(game,kFoe,b,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real choices advance one FSM round");
}

void wound(Source& game) {
    const auto& ctx = game.context();
    const int pp = pet(ctx,kFoe).skills[0].pp;
    turn(game,Action::Skip,0,Action::SelectSkill);
    CHECK(kMax-pet(ctx,kOwner).hp() > kHeal && pet(ctx,kOwner).hp() > 0 && pet(ctx,kFoe).skills[0].pp == pp-1,
          "real original 10037 opens more than one eighth missing HP without direct mutation");
}

bool live(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.rule_center_.entries(),[&](const auto& t) {
        return t.source_effect_id == 170 && !ctx.rule_center_.is_expired(t,ctx.roundCount);
    });
}

struct Result { int raw,red,pink,heal; bool operator==(const Result&) const = default; };

Result mixed(auto& game,bool cast,bool protected_now,bool swap=false) {
    const auto& ctx = game.context();
    const auto& guard = (swap ? ctx.seerRobot[kOwner].elfPets[1] : pet(ctx,kOwner)).skills[0];
    const auto& move = pet(ctx,kFoe).skills[1];
    check_native(guard,170,{8});
    check_native(move,93,{100,kPink});
    CHECK(guard.id == kMove && guard.must_hit && guard.type == SkillType::Attribute && guard.accuracy == 100 && guard.priority == 0 &&
              guard.maxPP == 10 && guard.carryEffects.empty() && move.id == kMixed && move.must_hit && move.maxPP == 5,
          "both genuine loaded skills preserve all original gates, resource costs and the fixed clause");
    const int hp = swap ? ctx.seerRobot[kOwner].elfPets[1].hp() : pet(ctx,kOwner).hp();
    const int pp = guard.pp,foe_pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    CHECK(!live(ctx),"no previous-round ward is already active at the actual decision");
    turn(game,swap ? Action::ChoosePet : (cast ? Action::SelectSkill : Action::Skip),swap ? 1 : 0,Action::SelectSkill,1);
    CHECK(guard.pp == pp-int(cast) && move.pp == foe_pp-1 && ctx.rng().draw_count() == draws+1,
          "authentic must-hit and original fixed clause still cost real PP and one red variance draw");
    const int raw = ctx.ws.raw_attack_damage[kFoe];
    CHECK(raw > 0,"the genuine red probe reaches the ordinary damage calculation");
    const int healed = protected_now ? kHeal : 0;
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner],healed,"the original first-only clause restores exactly one eighth of max HP");
    const int landed = hp+healed-pet(ctx,kOwner).hp();
    CHECK_EQ(landed,protected_now ? 0 : raw+kPink,"both original wards suppress current-round real fixed and red separately only if first");
    for (const auto [kind,amount] : {std::pair{int(DamageKind::NORMAL),raw},std::pair{int(DamageKind::FIXED),kPink}}) {
        const int events = count_events(ctx,from,[&](const auto& e) {
            return e.type == (protected_now ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE) &&
                   e.actor == kFoe && e.target == kOwner && e.amount == amount && e.damage_kind == kind;
        });
        CHECK_EQ(events,1,"real event tape identifies each actual immunity or damage segment independently");
    }
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == healed;
    }),int(protected_now),"real heal event is separate from both immune damage events");
    CHECK(!live(ctx),"both genuine current-round wards are inactive at the next legal decision");
    std::cout << "170: cast=" << cast << " first=" << protected_now << " raw=" << raw << " landed=" << landed << " heal=" << healed << std::endl;
    return {raw,protected_now ? 0 : raw,protected_now ? 0 : kPink,healed};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG draws");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed),slow(fixture(false),kSeed);
    wound(mother);
    wound(direct);
    wound(slow);
    const Result opened = mixed(mother,true,true), straight = mixed(direct,true,true), late = mixed(slow,true,false);
    CHECK(opened == straight && opened.raw == late.raw && opened.heal == kHeal && late.red == late.raw && late.pink == kPink &&
              cursor(mother.context()) == cursor(slow.context()),"same actual variance and full input; only the real first mover heals and avoids both segments");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent genuine dual immunity and heal reached the same real decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const int healed_hp = pet(root,kOwner).hp();
    CHECK_EQ(pet(replay,kOwner).hp(),healed_hp,"170 clone retains the actual first-mover HP restoration");
    CHECK_EQ(replay.ws.last_heal_amount[kOwner],kHeal,"the genuine heal ledger also survived admission");
    parked.matches(replay,"actual healed HP, paid PP and full damage tape copy before any replay step");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Result switched = mixed(*sibling,false,false,true);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].hp() == healed_hp,
          "the real alternate fighter receives both segments without changing the original healed slot");
    const Exact alternate(other);
    for (bool cast : {false,true}) {
        const Exact before(direct.context());
        const Result result = mixed(*fork,cast,cast);
        before.matches(direct.context(),"genuine replay inputs leave independent play parked");
        CHECK(result == mixed(direct,cast,cast),"matching real next-round raw inputs give the same outcomes");
        if (!cast) CHECK(result == switched && cursor(replay) == cursor(other),"the previous real ward does not survive even with identical later damage rolls");
        Exact(direct.context()).matches(replay,"same genuine HP, PP, stages, timers, buckets, RNG and tape");
        parked.matches(root,"replay cannot spend the original restored HP");
        alternate.matches(other,"replay cannot advance the genuinely different roster slot");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
