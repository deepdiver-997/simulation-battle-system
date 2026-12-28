// Real 37086 [874:3,350] keeps a value-only DETECT callback. Native mixed
// attacks test real red suppression, unaffected percent-independent fixed,
// and the original ON_STAGE window / expiry.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kWard = 37086, kPlain = 10004, kMixed = 19781, kBasic = 10037;
constexpr int kThreshold = 350, kPink = 250;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(bool strong=false) {
    const std::array<int,5> moves{kWard,kPlain,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"low red window",moves,200,190,6800);
    const auto reserve = scenario::make_pet(2,"low red reserve",moves,200,190,6900);
    const auto foe = scenario::make_pet(3,"mixed red window probe",{kMixed,kBasic,kBasic,kBasic,kBasic},140,strong ? 470 : 180,6900);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

struct Hit { int raw, landed; bool operator==(const Hit&) const = default; };

Hit mixed(auto& game,Action own,int own_slot,bool suppressed) {
    const auto& ctx = game.context();
    const int old_slot = ctx.on_stage[kOwner];
    const auto& old = pet(ctx,kOwner);
    const int old_hp = old.hp();
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[own_slot] : old;
    const auto& attack = pet(ctx,kFoe).skills[0];
    const auto& opening = old.skills[own_slot];
    check_native(attack,93,{100,kPink});
    CHECK(attack.id == kMixed && attack.must_hit && attack.maxPP == 5,"use whole authentic mixed attack with real red, fixed and finite PP");
    if (own == Action::SelectSkill && own_slot == 0) {
        check_native(opening,874,{3,kThreshold});
        CHECK(opening.id == kWard && opening.type == SkillType::Physical && opening.power == 140 && opening.accuracy == 95 &&
                  !opening.must_hit && opening.priority == 0 && opening.maxPP == 5 && opening.carryEffects.empty(),
              "actual 37086 keeps original damage, natural accuracy, priority and finite PP");
    }
    if (own == Action::SelectSkill && own_slot == 1) {
        CHECK(opening.id == kPlain && !opening.must_hit && opening.accuracy == 100 && opening.effectBranches().empty(),
              "real control attack has the same two draws and does not create any callback");
    }
    const int hp = target.hp(), pp = attack.pp, own_pp = opening.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (own == Action::SelectSkill) {
        CHECK(witness.next()%100 < opening.accuracy,"original accuracy naturally hits and really reaches the cast");
        (void)witness.next();
    }
    (void)witness.next();
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,Action::SelectSkill,0);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && attack.pp == pp-1 && opening.pp == own_pp-int(own == Action::SelectSkill) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"real selected moves consume original finite PP and unforced rolls");
    const int raw = ctx.ws.raw_attack_damage[kFoe], red = hp-target.hp()-kPink;
    CHECK(raw > 0 && (!suppressed || raw < kThreshold),"real red below the original strict threshold is available to the actual callback");
    CHECK_EQ(red,suppressed ? 0 : raw,"874 cloned detector suppresses the actual below-threshold red but not fixed");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == own_slot &&
                                        ctx.seerRobot[kOwner].elfPets[old_slot].hp() == old_hp,
                                        "the genuine switch puts both actual segments on the new holder only");
    for (const auto kind : {DamageKind::NORMAL,DamageKind::FIXED}) {
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
                   e.damage_kind == int(kind) && e.amount == (kind == DamageKind::NORMAL ? red : kPink);
        }),kind == DamageKind::FIXED || !suppressed ? 1 : 0,"actual fixed and applicable normal events are separately recorded");
    }
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ATTACK_BLOCKED && e.actor == kFoe && e.target == kOwner;
    }),int(suppressed),"actual zero final uses the normal blocked-attack event");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_DAMAGE_IMMUNED && e.actor == kFoe && e.target == kOwner;
    }),0,"the detector doesn't synthesize a RuleCenter damage immunity event");
    std::cout << "874: round=" << round << " slot=" << ctx.on_stage[kOwner] << " raw=" << raw << " red=" << red << " fixed=" << kPink << std::endl;
    return {raw,red};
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
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), plain(fixture(),kSeed), high(fixture(true),kSeed);
    const auto first = mixed(mother,Action::SelectSkill,0,true), ordinary = mixed(plain,Action::SelectSkill,1,false);
    const auto large = mixed(high,Action::SelectSkill,0,false);
    CHECK(first == mixed(direct,Action::SelectSkill,0,true) && first.raw == ordinary.raw && ordinary.landed == ordinary.raw &&
              large.raw >= kThreshold && large.landed == large.raw && cursor(mother.context()) == cursor(plain.context()) &&
              cursor(mother.context()) == cursor(high.context()),"same variance gives genuine low-red suppression only with the detector, and above-threshold red still lands");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original low-red window activation reached the same decision");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto swapped = mixed(*sibling,Action::ChoosePet,1,false);
    CHECK(other.on_stage[kOwner] == 1 && swapped.landed == swapped.raw,"the genuinely replaced caster invalidates old detector scope");
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"the actual post-trigger decision admits a live copy with the original state");
    for (const bool protected_now : {true,true,false}) {
        const Exact before(direct.context());
        const auto result = mixed(*fork,Action::Skip,0,protected_now);
        before.matches(direct.context(),"real continuation on a clone cannot advance independent play");
        CHECK(result == mixed(direct,Action::Skip,0,protected_now),"actually matching attacks preserve the original window boundary");
        Exact(direct.context()).matches(replay,"same real HP, PP, stages, timers, RNG, buckets and state tape");
        parked.matches(root,"the continued live detector cannot damage or advance the source");
        alternate.matches(other,"the continued detector cannot change the real alternate roster slot");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
