// Actual 479 carriers distinguish a direct self debit from the independent FIXED hit.
// A genuine prior wound also exercises the original strict residual threshold.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 1000, kFoeHp = 8000;
constexpr int kMain = 28324, kSingle = 23168, kSmall = 22197, kHalf = 28849, kFifth = 20343, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto skills = std::array{kMain,kSingle,kSmall,kBasic,kBasic};
    const auto self = scenario::make_pet(1,"genuine self-cost caster",skills,210,220,kMax);
    const auto fresh = scenario::make_pet(1,"actual untouched self-cost replacement",skills,210,220,kMax);
    const auto foe = scenario::make_pet(2,"genuine prior wound and fixed target",{kHalf,kFifth,kBasic,kBasic,kBasic},150,180,kFoeHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({self,fresh,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void wound(Source& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    const int denom = slot == 0 ? 2 : 5;
    check_native(move,28,{denom});
    CHECK(move.id == (slot == 0 ? kHalf : kFifth) && move.must_hit == (slot == 0),"real earlier wound follows its original hit policy");
    SbsRng rng(ctx.rng());
    if (!move.must_hit) CHECK(rng.next()%100 < move.accuracy,"real fifth-HP wound must land on its own natural ticket");
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(hp-pet(ctx,kOwner).hp() == kMax/denom && pp-move.pp == 1 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "real prior pure-pink wound reached its intended non-default actual HP and spent native PP");
}

struct Hit { int hp,debit; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool dies=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int cost = slot == 2 ? 200 : 300, fixed = slot == 1 ? 400 : 300;
    check_native(move,479,{cost,fixed,cost,1});
    const auto ids = std::array{kMain,kSingle,kSmall};
    const auto limits = std::array{20,1,5};
    CHECK(move.id == ids[slot] && move.type == SkillType::Attribute && move.power == 0 &&
              move.must_hit && move.priority == 0 && move.accuracy == (slot == 0 ? 95 : 100) &&
              move.maxPP == limits[slot] && move.carryEffects.empty(),"full original Attribute moves retain actual accuracy flags and their distinct finite PP");
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp, target = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    if (dies) CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH,"exact threshold reaches a real death replacement decision");
    else fresh_decision(ctx);
    const int left = pet(ctx,kOwner).hp();
    CHECK_EQ(left,hp < cost ? 1 : hp-cost,"real native strict less-than threshold applies only to the raw self debit");
    CHECK(target-pet(ctx,kFoe).hp() == fixed && pp-move.pp == 1 && cursor(ctx) == rng,
          "genuine fixed target damage and finite PP are independent of nonrandom native self debit");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == -1 && e.target == kFoe &&
               e.damage_kind == int(DamageKind::FIXED) && e.amount == fixed;
    }),1,"original opposing damage is exactly one real FIXED event");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.target == kOwner;
    }),0,"raw self loss is not an extra true, pink or red damage event");
    return {left,fixed};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG match");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), equality(fixture(),1234u);
    for (auto* g : {&mother,&direct,&equality}) wound(*g,0);
    const auto paid = cast(mother,0), independently_paid = cast(direct,0);
    CHECK(paid == independently_paid && paid.hp == 200 && paid.debit == 300,
          "real wounded original owner actually pays 300 health before legal fork");
    wound(equality,1);
    const auto equal = cast(equality,0,true);
    CHECK_EQ(equal.hp,0,"actual HP exactly equal to the threshold uses native debit, not the residual path");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real prior damage and original self debit reproduce the exact decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kOwner).hp(),200,"479 clone retains the original direct self HP cost");
    CHECK_EQ(pet(replay,kFoe).hp(),kFoeHp-300,"independent real 479 FIXED target debit survives admission");
    parked.matches(replay,"clone matches the actual paid cost and all state at the legal decision");
    auto sibling = mother.clone();
    const auto& alternative = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(alternative);
    const auto healthy = cast(*sibling,1);
    const Exact branch(alternative);
    for (int slot : {1,0}) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,slot);
        if (slot == 1) CHECK(actual.hp == 1 && healthy.hp == 700 && actual.debit == healthy.debit &&
                               pet(replay,kOwner).skills[1].pp == 0 && pet(alternative,kOwner).skills[1].pp == 0 &&
                               alternative.seerRobot[kOwner].elfPets[0].hp() == 200,
                           "actual fresh replacement pays ordinary cost while wounded caster retains one HP and both spend finite one-use PP");
        before.matches(direct.context(),"actual clone continuations cannot advance independent battle");
        const auto expected = cast(direct,slot);
        CHECK(actual == expected,"actual original residual path settles identically in independent replay");
        Exact(direct.context()).matches(replay,"both runs retain exact HP, PP, stages, raw timers, timing state, RNG and tape");
        parked.matches(root,"copy cannot change original already paid self-cost decision");
        branch.matches(alternative,"actual healthy switch remains isolated from repeated low-health use");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
