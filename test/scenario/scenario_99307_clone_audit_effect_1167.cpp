// Full 34591 retains native 765 removal of new boosts and 679 heal block.
// True 1167 recovery requires actual reversal of a prior negative stage.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 7000, kFull = 34591, kOther = 31585;
constexpr int kWound = 20343, kGrowl = 20002, kBoost = 20010, kHeal = 20309, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kFull,kOther,kBasic,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual negative reversal caster",party,220,220,kMax);
    const auto reserve = scenario::make_pet(1,"genuine unboosted replacement",party,220,220,kMax);
    const auto foe = scenario::make_pet(2,"actual negative stage and wound source",{kWound,kGrowl,kBoost,kHeal,kBasic},150,180,8300);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void prepare(Source& game,bool lowers) {
    const auto& ctx = game.context();
    const auto& wound = pet(ctx,kFoe).skills[0];
    const auto& growl = pet(ctx,kFoe).skills[1];
    check_native(wound,28,{5});
    check_native(growl,5,{0,100,-1});
    CHECK(wound.id == kWound && growl.id == kGrowl && !wound.must_hit && !growl.must_hit &&
              wound.accuracy == 100 && growl.accuracy == 100,"original pure pink and native negative producer use their real odds");
    const int round = ctx.roundCount, pp = wound.pp, growl_pp = growl.pp;
    SbsRng witness(ctx.rng());
    witness.next();
    if (lowers) witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,lowers ? Action::SelectSkill : Action::Skip,int(lowers));
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+2 && pp-wound.pp == 1 && growl_pp-growl.pp == int(lowers) &&
              pet(ctx,kOwner).hp() == kMax-kMax/5 && ctx.ability_levels[kOwner][0] == -int(lowers) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual incoming pink and actual negative stage or absent identical wounds are achieved through real moves");
}

struct Hit { int healed,red,level; bool operator==(const Hit&) const = default; };

Hit cast(Source& game,int slot,bool lowers,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        const auto ids = std::array{1167,765,679};
        const auto args = std::array{std::vector{kOwner,kFoe},std::vector{kOwner,kFoe,3},std::vector{kOwner,kFoe,3}};
        CHECK(hit.size() == ids.size(),"complete popular real attack keeps all original native clauses");
        for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                             EffectFactory::is_clone_audited(hit[i].effect),"all actual owned arguments and native winner functions remain intact");
    } else check_native(move,1167,{});
    CHECK(move.id == (slot == 0 ? kFull : kOther) && move.type == SkillType::Special && move.accuracy == 95 &&
              move.must_hit == (slot == 0) && move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty() &&
              move.power == (slot == 0 ? 140 : 150),"whole original carriers keep real category, finite PP and unmodified natural or guaranteed hit");
    const int round = ctx.roundCount, self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (!move.must_hit) CHECK((witness.next()%100 >= move.accuracy) == miss,"true alternate native reversal uses original natural odds");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int heal = pet(ctx,kOwner).hp()-self, red = target-pet(ctx,kFoe).hp();
    const int level = ctx.ability_levels[kOwner][0];
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && red == ctx.ws.raw_attack_damage[kOwner] && (red > 0) == !miss &&
              heal == (lowers && !miss ? kMax-self : 0) && level == (lowers ? (miss ? -1 : 1) : 0) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"genuine successful reversal turns negative to positive and only then restores actual missing HP");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == heal;
    }),int(heal > 0),"actual native restoration has a separate genuine HP event");
    CHECK(ctx.is_immune(kFoe,ImmunityType::HEAL_BLOCK,State::BATTLE_FIRST_SKILL_EFFECT) == (slot == 0),
          "full real carrier independently grants its original opposing heal block");
    return {heal,red,level};
}

int follow(auto& game,int slot,int expected) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[2];
    const auto& move = pet(ctx,kFoe).skills[slot];
    if (slot == 2) check_native(move,4,{0,100,2});
    else check_native(move,43,{3});
    CHECK(own.id == kBasic && own.must_hit && own.maxPP == 20 && (move.id == (slot == 2 ? kBoost : kHeal)) && move.must_hit,
          "actual ordinary physical attack, rival boosts and recovery use authentic production skills");
    const int round = ctx.roundCount, pp = move.pp, own_pp = own.pp, hp = pet(ctx,kFoe).hp(), stage = ctx.ability_levels[kFoe][0];
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (slot == 2) witness.next();
    submit(game,kOwner,slot == 2 ? Action::SelectSkill : Action::Skip,slot == 2 ? 2 : 0);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && own_pp-own.pp == int(slot == 2) &&
              (red > 0) == (slot == 2) && hp-pet(ctx,kFoe).hp() == red-expected && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual continuation distinguishes genuine physical red and original opponent recovery before and after companion expiry");
    if (slot == 2) CHECK(ctx.ability_levels[kFoe][0] == stage && count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == 0;
    }) == 2,"retained genuine 765 companion catches actual +2 and independently rolls it back");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), alternate_carrier(fixture(),1234u), none(fixture(),1234u), missed(fixture(),2u);
    for (auto* g : {&mother,&direct,&alternate_carrier,&missed}) prepare(*g,true);
    prepare(none,false);
    const auto first = cast(mother,0,true), ref = cast(direct,0,true), other_heal = cast(alternate_carrier,1,true),
        no_heal = cast(none,0,false), miss = cast(missed,1,true,true);
    CHECK(first == ref && first.healed == kMax/5 && other_heal.healed == first.healed && no_heal.healed == 0 && miss.level == -1,
          "actual native success is distinct from wounded negative-free target and original genuine natural miss");
    const auto& root = mother.context();
    const int own_hp = pet(root,kOwner).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual reversal and healed HP plus both original companions reach identical checkpoint");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kOwner).hp(),own_hp,"1167 clone retains actual full HP from successful original stat reversal");
    parked.matches(replay,"actual original healing, positive reversed stage and full native companion state survive copy");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][0] == 0 && cursor(other) == cursor(root),
          "real alternate caster switch leaves the original reversed stage behind without consuming RNG");
    const int alt_red = follow(*sibling,2,0);
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const int slot = i == 0 ? 2 : 3;
        const int heal = i == 2 ? 8300-pet(replay,kFoe).hp() : 0;
        const int actual = follow(*fork,slot,heal);
        if (i == 0) CHECK(actual > alt_red && cursor(replay) == cursor(other),"actual original reversed level produces higher same-variance red than genuine neutral replacement");
        before.matches(direct.context(),"actual copied reversal and heal block never advance independent play");
        const int expected = follow(direct,slot,heal);
        CHECK_EQ(actual,expected,"genuine native red and original companion expiry match independently");
        Exact(direct.context()).matches(replay,"actual HP, PP, levels, raw timers, buckets, RNG and full tape agree");
        parked.matches(root,"cloned later HP cannot revise actual initial reversal or healing");
        alternate.matches(other,"true different alternate caster remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
