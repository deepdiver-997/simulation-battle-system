// Authentic full 35844 keeps its parsed early PP branch. The separate
// native 147 late branch creates real Sleep and later controls actual PP use.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 147, kFull = 35844, kChance = 12679, kBasic = 10037;
constexpr int kOther = 20012, kAncient = 20050, kSleep = int(AbnormalStatusId::Sleep);

std::array<SeerRobot,2> fixture(bool first=false) {
    const auto own = scenario::make_pet(1,"actual late Sleep caster",{kFull,kChance,kBasic,kBasic,kBasic},200,220,6800);
    const auto moves = std::array{kOther,kAncient,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"actual sleep target",moves,first ? 140 : 250,180,7600);
    const auto reserve = scenario::make_pet(2,"actual healthy replacement",moves,250,180,7600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int sleep_end(const BattleContext& ctx) { return ctx.get_abnormal_status_end_round(kFoe,kSleep); }

struct Hit { int ticket,gate,red; bool operator==(const Hit&) const = default; };

Hit cast(Source& game,int slot,bool later,bool ward=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& support = pet(ctx,kFoe).skills[int(ward)];
    const int chance = slot == 0 ? 100 : 30;
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == 700 && hit[1].effect.id == kEffect &&
                  Skills::is_parsed_unit_effect(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect) &&
                  hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,100,kSleep}),
              "whole popular native carrier preserves the real parsed early PP clause before its native later Sleep clause");
    } else check_native(move,kEffect,{chance,kSleep});
    check_native(support,ward ? 48 : 47,{5});
    CHECK(move.id == (slot == 0 ? kFull : kChance) && move.type == SkillType::Special && move.power == (slot == 0 ? 130 : 80) &&
              !move.must_hit && move.accuracy == (slot == 0 ? 95 : 100) && move.maxPP == (slot == 0 ? 10 : 20) &&
              move.priority == 0 && move.carryEffects.empty() && support.id == (ward ? kAncient : kOther) && support.must_hit,
          "authentic skill and order comparison keep original natural hit odds and finite PP");
    std::array<int,5> old_pp{};
    for (int i=0; i<5; ++i) old_pp[i] = pet(ctx,kFoe).skills[i].pp;
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = witness.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"real native hit test keeps its actual natural value");
    const int gate = !miss && later && chance < 100 ? witness.next()%100 : -1;
    if (!miss) witness.next();
    const bool landed = !miss && later && !ward && (chance == 100 || gate < chance);
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::SelectSkill,int(ward));
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(ctx.roundCount == round+1 && ctx.is_second_mover(kOwner) == later && pp-move.pp == 1 && (red > 0) == !miss &&
              red == ctx.ws.raw_attack_damage[kOwner] && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual original hit consumes separate chance only after a qualifying later action and preserves the exact red ledger");
    const int debit = slot == 0 && !miss && !later ? 2 : 0;
    for (int i=0; i<5; ++i) CHECK_EQ(pet(ctx,kFoe).skills[i].pp,old_pp[i]-int(i == int(ward))-debit,
                                   "actual earlier PP companion remains fully effective and never confounds the later native Sleep");
    CHECK(ctx.has_active_abnormal_status(kFoe,kSleep) == landed && (!landed || sleep_end(ctx) == round+2),
          "real later clause applies a genuine two-round Sleep only when it passes original chance and immunity");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kSleep;
    }),int(landed),"native actual applied status is independently present in the real ledger");
    if (ward) CHECK(ctx.is_immune(kFoe,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT),"the original prior true Ancient ward is actually active");
    std::cout << "147: ticket=" << ticket << " chance=" << gate << " later=" << later << " red=" << red << " sleep=" << landed << std::endl;
    return {ticket,gate,red};
}

int reply(auto& game,bool blocked) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[2];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty() &&
              ctx.has_active_abnormal_status(kFoe,kSleep) == blocked,"genuine requested attack is about to use its original legal move and actual status");
    const int pp = move.pp, hp = pet(ctx,kOwner).hp(), round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    if (!blocked) witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,2);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kOwner).hp();
    CHECK(ctx.roundCount == round+1 && pp-move.pp == int(!blocked) && red == ctx.ws.raw_attack_damage[kFoe] &&
              (red > 0) == !blocked && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "real copied Sleep blocks actual attack and finite PP; native expiry permits ordinary red and its genuine variance draw");
    return red;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), early(fixture(true),1234u), success(fixture(),65u),
        failure(fixture(),1234u), immune(fixture(),1234u), missed(fixture(),14u);
    const auto first = cast(mother,0,true), ref = cast(direct,0,true), fast = cast(early,0,false);
    const auto yes = cast(success,1,true), no = cast(failure,1,true), guard = cast(immune,0,true,true), miss = cast(missed,0,true,false,true);
    CHECK(first == ref && fast == first && yes.gate == 9 && no.gate == 52 && guard.red == first.red && miss.ticket == 98 && miss.red == 0,
          "actual native order, full earlier PP route, independent chance success/failure, real ward and natural miss stay distinct");
    const auto& root = mother.context();
    const int end = sleep_end(root);
    const Exact parked(root);
    parked.matches(direct.context(),"independent original later hit creates same real timed Sleep and untouched next input");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(sleep_end(replay),end,"147 clone retains genuine original later-mover Sleep deadline");
    parked.matches(replay,"actual native Sleep, original PP and prior recorded red survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::Skip);
    submit(*sibling,kFoe,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && !other.has_active_abnormal_status(kFoe,kSleep) && cursor(other) == cursor(root),
          "real replacement clears old genuine Sleep without consuming an attack roll");
    CHECK(reply(*sibling,false) > 0,"different genuine awake target pays its own PP and hits normally");
    const Exact alternate(other);
    for (bool blocked : {true,false}) {
        const Exact before(direct.context());
        const int actual = reply(*fork,blocked);
        before.matches(direct.context(),"cloned exact control does not advance independent play");
        const int expected = reply(direct,blocked);
        CHECK_EQ(actual,expected,"actual Sleep block and genuine later expiry agree in direct continuation");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, timing buckets, RNG and tape match");
        parked.matches(root,"real copied status and later input cannot modify original");
        alternate.matches(other,"the actual different awake replacement stays isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
