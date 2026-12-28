// Full popular 37003 retains 514's real opponent-loss pink alongside the
// original own-loss pink of 436. Both earlier wounds are real battle actions.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 7500, kFoeMax = 9000;
constexpr int kFull = 37003, kSmall = 13632, kOther = 14104, kPink = 20343, kHeal = 20309, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kFull,kSmall,kOther,kPink,kHeal};
    const auto own = scenario::make_pet(1,"actual wounded pink caster",party,200,220,kMax);
    const auto reserve = scenario::make_pet(1,"actual unwounded replacement",party,200,220,kMax);
    const auto foe = scenario::make_pet(2,"actual independently wounded target",{kPink,kBasic,kBasic,kBasic,kBasic},150,180,kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void wound(Source& game,int side) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,side).skills[side == kOwner ? 3 : 0];
    check_native(move,28,{5});
    CHECK(move.id == kPink && !move.must_hit && move.priority == 0 && move.accuracy == 100 && move.maxPP == 20,
          "earlier genuine source of wound uses exact original finite PP and natural aim");
    const int pp = move.pp, round = ctx.roundCount, target = 1-side, hp = pet(ctx,target).hp();
    SbsRng witness(ctx.rng());
    witness.next();
    submit(game,kOwner,side == kOwner ? Action::SelectSkill : Action::Skip,side == kOwner ? 3 : 0);
    submit(game,kFoe,side == kFoe ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && hp-pet(ctx,target).hp() == (target == kOwner ? kMax : kFoeMax)/5 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual owner- and opponent-loss inputs arise from ordinary genuine pure pink actions");
}

struct Hit { int ticket,red,own_pink,opp_pink; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int pct = std::array{40,30,20}[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == 436 && hit[1].effect.id == 514 &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect) &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,40}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,40}),
              "native popular full carrier keeps both pink formulas as distinct original clauses in exact order");
    } else check_native(move,436,{pct});
    CHECK(move.id == (std::array{kFull,kSmall,kOther}[slot]) && move.type == (slot == 1 ? SkillType::Special : SkillType::Physical) &&
              move.power == (slot == 0 ? 140 : 80) && move.maxPP == (std::array{5,10,20}[slot]) &&
              move.accuracy == (slot == 0 ? 95 : 100) && move.priority == (slot == 0 ? 0 : 1) && !move.must_hit && move.carryEffects.empty(),
          "actual original red and two native single- and double-pink carrier variants retain finite PP and genuine accuracy");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pre_hp = pet(ctx,kOwner).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = witness.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"original natural hit/miss remains active");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int own_pink = miss ? 0 : (kMax-pre_hp)*pct/100;
    const int opp_pink = !miss && slot == 0 ? (kFoeMax-hp+own_pink)*pct/100 : 0;
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK_EQ(hp-pet(ctx,kFoe).hp(),red+own_pink+opp_pink,"true own-loss and opponent-loss pink resolve separately before actual red");
    CHECK(ctx.roundCount == round+1 && pre_hp == pet(ctx,kOwner).hp() && pp-move.pp == 1 && (red > 0) == !miss &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"true red and original natural RNG remain unchanged by both pink calculations");
    std::vector<int> actual,expected;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe) actual.push_back(e.amount);
        return false;
    });
    for (int result : {own_pink,opp_pink,red}) if (result > 0) expected.push_back(result);
    CHECK(actual == expected,"actual separate event order matches both exact pink input sources and landed red");
    std::cout << "436: round=" << round << " red=" << red << " own=" << own_pink << " opp=" << opp_pink << std::endl;
    return {ticket,red,own_pink,opp_pink};
}

void heal(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[4];
    check_native(move,43,{3});
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill,4);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(move.id == kHeal && move.must_hit && pp-move.pp == 1 && pet(ctx,kFoe).hp() == hp &&
              pet(ctx,kOwner).hp() == kMax && cursor(ctx) == rng,"real original heal actually removes the previous own-loss input");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), no_own_loss(fixture(),1234u), missed(fixture(),2u);
    for (auto* g : {&mother,&direct}) {
        wound(*g,kFoe);
        wound(*g,kOwner);
    }
    wound(no_own_loss,kOwner);
    wound(missed,kFoe);
    const auto first = cast(mother,0), ref = cast(direct,0), healthy = cast(no_own_loss,0), miss = cast(missed,0,true);
    CHECK(first == ref && first.own_pink == 600 && first.opp_pink == 960 && healthy.own_pink == 0 && healthy.opp_pink == 720 &&
              miss.ticket == 98 && miss.own_pink == 0 && miss.opp_pink == 0,
          "whole real full carrier distinguishes separately sourced pink, healthy owner and genuine miss");
    const auto& root = mother.context();
    const int target_hp = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original combined pink leads to same untouched legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),target_hp,"436 clone retains the actual own-loss pink HP debit");
    parked.matches(replay,"clone retains both real pink debits and red without conflating their original sources");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp() && cursor(other) == cursor(root),
          "genuine healthy substitute has no own loss and leaves prior caster's wound intact");
    const auto alternate_hit = cast(*sibling,1);
    const Exact alternate(other);
    for (int i=0; i<2; ++i) {
        if (i == 1) {
            heal(*fork);
            heal(direct);
        }
        const Exact before(direct.context());
        const auto actual = cast(*fork,i+1);
        if (i == 0) CHECK(actual.ticket == alternate_hit.ticket && actual.red == alternate_hit.red && actual.own_pink == 450 && alternate_hit.own_pink == 0,
                          "actual simultaneous draws isolate original lost HP from genuine healthy caster replacement");
        else CHECK(actual.own_pink == 0,"true full HP after recovery produces no conditional percent segment");
        before.matches(direct.context(),"actual cloned output cannot advance independent play");
        const auto expected = cast(direct,i+1);
        CHECK(actual == expected,"actual matched red and own-loss amount reproduce exactly");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, timing buckets, RNG and full tape agree");
        parked.matches(root,"actual cloned healing and follow-up cannot rewrite original wound or pink");
        alternate.matches(other,"true healthy alternate caster branch remains separate");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
