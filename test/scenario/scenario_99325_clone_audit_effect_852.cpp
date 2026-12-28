// Full native 36080 retains its independent red increase and rounds doubled pink only once.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 852, kFull = 36080, kBasic = 10037;
constexpr int kHalf = 28849, kFifth = 20343, kSeal = 27621, kMax = 7203, kTarget = 16000;

std::array<SeerRobot,2> fixture(int max=kMax) {
    const auto bar = std::array{kFull,kBasic,kBasic,kBasic,kBasic};
    const auto self = scenario::make_pet(1,"genuine odd maximum native drain caster",bar,225,220,max);
    const auto alternate = scenario::make_pet(1,"actual different maximum native caster",bar,225,220,6200);
    const auto foe = scenario::make_pet(2,"actual separate wound and recovery seal source",{kHalf,kFifth,kSeal,kBasic,kBasic},150,180,kTarget);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({self,alternate,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int maximum(const ElfPet& p) { return p.numericalBase[NumericalPropertyIndex::HP]; }

void prepare(Source& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    if (slot == 2) check_native(move,679,{2});
    else check_native(move,28,{slot == 0 ? 2 : 5});
    const auto ids = std::array{kHalf,kFifth,kSeal};
    CHECK(move.id == ids[slot] && move.must_hit == (slot == 0),"original wound and original separate seal use genuine IDs and hit flags");
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    SbsRng rng(ctx.rng());
    if (!move.must_hit) CHECK(rng.next()%100 < move.accuracy,"genuine original 95 or 100 accuracy hits naturally");
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && hp-pet(ctx,kOwner).hp() == (slot == 2 ? 0 : maximum(pet(ctx,kOwner))/(slot == 0 ? 2 : 5)) &&
              cursor(ctx) == std::pair(rng.state(),rng.draw_count()),"actual setup yields native declared HP deficit and exact RNG");
    if (slot == 2) CHECK(ctx.is_immune(kOwner,ImmunityType::HEAL_BLOCK,State::BATTLE_FIRST_SKILL_EFFECT),
                         "recovery seal was applied by its original genuine carrier");
}

struct Hit { int red,pink,heal; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,bool block=false,bool basic=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[int(basic)];
    if (basic) CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"truly different ordinary hit has no matching native pink");
    else {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == 769 && hit[1].effect.id == kEffect &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,120}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,30,2}) &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect) &&
                  move.id == kFull && move.type == SkillType::Physical && move.power == 150 && move.must_hit &&
                  move.priority == 0 && move.accuracy == 95 && move.maxPP == 5,"complete original physical carrier keeps real red-boost co-carrier, PP and original accuracy flags");
    }
    const int hp = pet(ctx,kOwner).hp(), max = maximum(pet(ctx,kOwner)), target = pet(ctx,kFoe).hp(), pp = move.pp;
    const int pink = basic ? 0 : max * (hp < max/2 ? 60 : 30)/100;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    rng.next();
    submit(game,kOwner,Action::SelectSkill,int(basic));
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = target-pet(ctx,kFoe).hp()-pink, heal = pet(ctx,kOwner).hp()-hp;
    CHECK(pp-move.pp == 1 && red > 0 && heal == (block ? 0 : std::min(pink,max-hp)) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "genuine fixed-precision percentage pink independent of original true red and actual capped or sealed heal");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::PERCENT_VALUE) && e.amount == pink;
    }),int(pink > 0),"real original percentage-value debit equals the one rounded native amount");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"independent landed red captures the original co-carrier output");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == heal;
    }),int(heal > 0),"real native recovery is counted separately from the genuine pink");
    return {red,pink,heal};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": same raw timers and exact RNG");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), equal(fixture(7200),1234u), blocked(fixture(),1234u);
    for (auto* game : {&mother,&direct,&blocked}) {
        prepare(*game,0);
        prepare(*game,1);
    }
    prepare(equal,0);
    prepare(blocked,2);
    const auto first = strike(mother), ref = strike(direct), threshold = strike(equal), barred = strike(blocked,true);
    CHECK(first == ref && first.pink == 4321 && first.pink != 2*(kMax*30/100) && first.heal == 4321 &&
              threshold.pink == 2160 && threshold.heal == 2160 && barred.pink == 4321 && barred.heal == 0,
          "real strict half gate, independent heal seal and once-rounded doubled nominal value are separately evidenced");
    const auto& root = mother.context();
    const int target = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"real independent threshold and exact prior outputs reproduce the legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),target,"852 clone retains the actual once-rounded doubled percentage debit");
    parked.matches(replay,"actual original heal, red and once-rounded pink remain separated at clone admission");
    auto sibling = mother.clone();
    const auto& alternative = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(alternative);
    CHECK(alternative.on_stage[kOwner] == 1 && cursor(alternative) == cursor(root),"true replacement owns a distinct actual maximum without an extra battle draw");
    const auto alternate = strike(*sibling);
    const Exact other(alternative);
    for (bool basic : {false,true}) {
        const Exact before(direct.context());
        const auto actual = strike(*fork,false,basic);
        if (!basic) CHECK(actual.red == alternate.red && actual.pink == 2160 && actual.heal == kMax-pet(root,kOwner).hp() &&
                              alternate.pink == 1860 && alternate.heal == 0,"same real red but different original max HP and heal room after genuine owner switch");
        before.matches(direct.context(),"advancing actual cloned second hit cannot advance independent healthy caster");
        CHECK(actual == strike(direct,false,basic),"same true native follow-up and neutral attack match independent results");
        Exact(direct.context()).matches(replay,"genuine HP, levels, PP, timing buckets, raw timers, RNG and tape agree");
        parked.matches(root,"fork continuation cannot alter original doubled pink or actual restoration");
        other.matches(alternative,"true different caster remains independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
