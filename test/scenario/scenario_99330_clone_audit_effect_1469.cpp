// Exercise the actual duplicate-register winner for 1469, not the legacy non-winner.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1469, kFull = 28835, kFixed = 28609, kPercent = 20343;
constexpr int kOppWound = 28849, kBasic = 10037, kHeal = 20309, kMax = 7200, kTarget = 12000;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kFull,kFixed,kPercent,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual pink amplifier and healing cast",bar,215,220,kMax);
    const auto reserve = scenario::make_pet(1,"genuine unamplified fresh replacement",bar,215,220,kMax);
    const auto foe = scenario::make_pet(2,"actual prior wound and later pink recipient",{kOppWound,kHeal,kBasic,kBasic,kBasic},150,180,kTarget);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void open(Source& game) {
    const auto& ctx = game.context();
    const auto& wound = pet(ctx,kFoe).skills[0];
    check_native(wound,28,{2});
    CHECK(wound.id == kOppWound && wound.must_hit && wound.priority == 1 && wound.maxPP == 2,"true setup wound uses unchanged raw carrier and finite PP");
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(pet(ctx,kOwner).hp() == kMax/2 && wound.pp == 1 && cursor(ctx) == rng,"actual genuine preceding cast creates exact room for 57 co-carrier");
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kFull && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 95 && move.priority == 0 && move.maxPP == 20 &&
              hit.size() == 2 && hit[0].effect.id == kEffect && hit[1].effect.id == 57 &&
              hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,3,30}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,3,4}) &&
              EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),"actual full original skill retains real winning 1469 and original independent 57 co-carrier");
    const auto from = ctx.tape_.samples().size();
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == 19 && pet(ctx,kOwner).hp() == kMax/2+kMax/4 && pet(ctx,kFoe).hp() == kTarget && cursor(ctx) == rng,
          "authentic 57 really heals prior wound while 1469 arms without directly damaging the target");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == kMax/4;
    }),1,"real independently retained 57 reports original actual recovery");
}

int cast(auto& game,int slot,bool amplified) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const bool fixed = slot == 1;
    if (fixed) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(move.id == kFixed && move.must_hit && move.priority == 0 && move.maxPP == 10 && hit.size() == 3 &&
                  hit[0].effect.id == 180 && hit[1].effect.id == 33 && hit[2].effect.id == 977 &&
                  hit[2].effect.args.owned_int_args == std::vector({kOwner,kFoe,3,2}) && EffectFactory::is_clone_audited(hit[2].effect),
              "the original fixed-damage witness preserves all carriers and genuine actor attribution");
        CHECK(pet(ctx,kOwner).hp() >= kMax/2,"real original 977 only pays its ordinary single fixed hit at this stage");
    } else {
        check_native(move,28,{5});
        CHECK(move.id == kPercent && !move.must_hit && move.accuracy == 100 && move.maxPP == 20,"actual original percentage source consumes its genuine accuracy ticket");
    }
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, base = kTarget/(fixed ? 3 : 5);
    SbsRng rng(ctx.rng());
    if (!fixed) rng.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int result = hp-pet(ctx,kFoe).hp();
    CHECK_EQ(result,base+(amplified ? base*30/100 : 0),"1469 copied genuine pink callback applies exact original multiplier on actual output");
    CHECK(pp-move.pp == 1 && ctx.ws.raw_attack_damage[kOwner] == 0 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "pure native pink/fixed comparison preserves zero red, finite PP and exact dice");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(fixed ? DamageKind::FIXED : DamageKind::PERCENT_VALUE) && e.amount == result;
    }),1,"real final damage-kind event disambiguates actual fixed or percentage output");
    return result;
}

void rest(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[1];
    check_native(move,43,{3});
    CHECK(move.id == kHeal && move.must_hit && move.maxPP == 10,"actual earlier wounded target uses native finite healing");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, round = ctx.roundCount;
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && pet(ctx,kFoe).hp()-hp == kTarget/3 && cursor(ctx) == rng,
          "actual real heal restores target HP and independently consumes the last originally eligible round");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": same raw timers and RNG");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u);
    open(mother);
    open(direct);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"exact independent real full original cast and native restore match");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"true original independently healed and armed pink decision successfully clones");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && cursor(other) == cursor(root) && pet(other,kOwner).hp() == kMax,
          "actual new unarmed owner has independent starting health and uses no extra dice on swap");
    const int plain = cast(*sibling,1,false);
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        if (i == 2) {
            rest(*fork);
            rest(direct);
            Exact(direct.context()).matches(replay,"real independent recovery uses the last active round without a new amplified attack");
        }
        const Exact before(direct.context());
        const int actual = cast(*fork,i == 0 ? 1 : 2,i<2);
        if (i == 0) CHECK(actual > plain && actual-plain == plain*30/100,"true swapped actor loses only original 1469 multiplier on the genuine fixed damage");
        before.matches(direct.context(),"advancing actual original pink clone cannot advance native reference");
        const int expected = cast(direct,i == 0 ? 1 : 2,i<2);
        CHECK_EQ(actual,expected,"same original fixed and percentile branches and actual expiry agree independently");
        Exact(direct.context()).matches(replay,"native HP, levels, exact PP, raw timers, buckets, RNG and complete tape agree");
        parked.matches(root,"actual amplified continuations never modify legal source decision");
        alternate.matches(other,"actual switched original unamplified branch remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
