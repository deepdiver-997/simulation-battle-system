// Real 33460 and 19078 use original maximum HP, not remaining HP or red.
// A true wounded caster, recovery, and differently sized replacement separate them.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 8400, kReserveMax = 6200, kTargetMax = 18000;
constexpr int kPopular = 33460, kSpecial = 19078, kWound = 28849, kBasic = 10037, kHeal = 20309;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kPopular,kSpecial,kHeal,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual original maximum HP caster",party,200,220,kMax);
    const auto reserve = scenario::make_pet(1,"true differently sized replacement",party,200,220,kReserveMax);
    const auto foe = scenario::make_pet(2,"actual HP ratio target",{kWound,kBasic,kBasic,kBasic,kBasic},150,180,kTargetMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void wound(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,28,{2});
    CHECK(move.id == kWound && move.must_hit && move.maxPP == 2 && move.priority == 1,"true source of wound keeps original guaranteed pure pink");
    const auto rng = cursor(ctx);
    const int pp = move.pp, round = ctx.roundCount;
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && pet(ctx,kOwner).hp() == kMax/2 && cursor(ctx) == rng,
          "actual native wound creates true current HP independent from base maximum and RNG");
}

struct Hit { int ticket,red,pink; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int index,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[index];
    const int pct = index == 0 ? 30 : 20;
    check_native(move,831,{pct});
    CHECK(move.id == (index == 0 ? kPopular : kSpecial) && move.type == (index == 0 ? SkillType::Physical : SkillType::Special) &&
              move.power == (index == 0 ? 130 : 150) && move.accuracy == 95 && move.priority == (index == 0 ? 0 : -1) &&
              move.maxPP == (index == 0 ? 10 : 5) && !move.must_hit && move.carryEffects.empty(),
          "two genuine production carriers retain original physical/special type, priority, natural odds and finite PP");
    const int hp = pet(ctx,kOwner).hp(), old_target = pet(ctx,kFoe).hp();
    const int maxhp = pet(ctx,kOwner).numericalBase[NumericalPropertyIndex::HP], pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = witness.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"the actual natural hit decides original maximum-based segment");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,index);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner], pink = old_target-pet(ctx,kFoe).hp()-red;
    CHECK_EQ(pink,miss ? 0 : maxhp*pct/100,"genuine 831 only samples actual caster maximum, independently of current HP and different mark");
    CHECK(ctx.roundCount == round+1 && hp == pet(ctx,kOwner).hp() && pp-move.pp == 1 && (red > 0) == !miss &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"original normal red, genuine finite usage and RNG do not change after pink settlement");
    std::vector<std::pair<int,int>> paid;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe) paid.emplace_back(e.damage_kind,e.amount);
        return false;
    });
    CHECK(paid == (miss ? std::vector<std::pair<int,int>>{} : std::vector<std::pair<int,int>>{{int(DamageKind::PERCENT_VALUE),pink},{int(DamageKind::NORMAL),red}}),
          "actual maximum-based pink and its original following normal damage remain separate real events");
    std::cout << "831: round=" << round << " max=" << maxhp << " current=" << hp << " red=" << red << " pink=" << pink << std::endl;
    return {ticket,red,pink};
}

void heal(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    check_native(move,43,{3});
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill,2);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(move.id == kHeal && move.must_hit && pp-move.pp == 1 && pet(ctx,kOwner).hp() == hp+kMax/3 && cursor(ctx) == rng,
          "real independent healing raises current HP only, leaving native maximum unchanged");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), full(fixture(),1234u), missed(fixture(),14u);
    wound(mother);
    wound(direct);
    const auto first = cast(mother,0), ref = cast(direct,0), healthy = cast(full,0), miss = cast(missed,0,true);
    CHECK(first == ref && first == healthy && first.pink == 2520 && miss.ticket == 98 && miss.pink == 0,
          "same original natural red and true max-based pink do not depend on current HP, and actual miss pays nothing");
    const auto& root = mother.context();
    const int target_hp = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual maximum-based pink reaches identical HP and tape decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),target_hp,"831 clone retains the actual original max-HP pink debit");
    parked.matches(replay,"actual real prior pink and red survive admission with their original separate damage histories");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].hp() == kMax/2 && cursor(other) == cursor(root),
          "true differently sized caster joins while original wound remains on the prior creature");
    const auto alternate_hit = cast(*sibling,1);
    const Exact alternate(other);
    for (int i=0; i<2; ++i) {
        if (i == 1) {
            heal(*fork);
            heal(direct);
        }
        const Exact before(direct.context());
        const auto actual = cast(*fork,1);
        CHECK(actual.pink == 1680 && alternate_hit.pink == 1240 && (i != 0 || (actual.ticket == alternate_hit.ticket && actual.red == alternate_hit.red)),
              "true same-variance special red isolates different actual max HP, and real healing leaves max-based pink unchanged");
        before.matches(direct.context(),"actual copied max-HP effect cannot advance independent play");
        const auto expected = cast(direct,1);
        CHECK(actual == expected,"independent native continuation agrees on both real damage components");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, levels, raw timers, timing buckets, RNG and full tape match");
        parked.matches(root,"actual copied recovery and attack cannot alter initial genuine pink debit");
        alternate.matches(other,"real separate replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
