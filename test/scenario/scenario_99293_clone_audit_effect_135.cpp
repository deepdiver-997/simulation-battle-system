// Complete original 14770 and 12546 set their own real red floors. The
// current FLOOR phase consumes them after the independent real mitigation.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kBig = 14770, kSmall = 12546, kBasic = 10037, kMitigate = 19282;

std::array<SeerRobot,2> fixture(int attack=60,bool fast=false) {
    const auto own = scenario::make_pet(1,"actual floor carrier",{kBig,kSmall,kBasic,kBasic,kBasic},200,attack,6800);
    const auto party = std::array{kMitigate,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"actual floor target",party,fast ? 240 : 150,180,8000);
    const auto reserve = scenario::make_pet(2,"actual different floor target",party,150,180,8000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

struct Hit { int ticket,base,red,floor; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,int slot,bool reduced=false,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const auto& mitigation = old.skills[0];
    const int floor = std::array{150,80,0}[slot];
    if (slot < 2) {
        check_native(move,135,{floor});
        CHECK(move.id == (slot == 0 ? kBig : kSmall) && move.type == (slot == 0 ? SkillType::Physical : SkillType::Special) &&
                  move.maxPP == (slot == 0 ? 10 : 20) && move.priority == 0 && move.accuracy == (slot == 0 ? 95 : 100) &&
                  !move.must_hit && move.power == (slot == 0 ? 130 : 80) && move.carryEffects.empty(),
              "genuine native floor carriers retain category, both original power values and finite usage");
    } else CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty(),"true neutral physical skill has no independent floor");
    if (reduced) {
        check_native(mitigation,599,{3,2,50});
        CHECK(mitigation.id == kMitigate && mitigation.priority == 0 && !mitigation.must_hit && mitigation.accuracy == 95 &&
                  mitigation.maxPP == 10,"true earlier half-reduction carrier remains intact");
    }
    const int round = ctx.roundCount, hp = target.hp(), old_hp = old.hp(), own_hp = pet(ctx,kOwner).hp(), pp = move.pp, opp_pp = mitigation.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (reduced) {
        CHECK(witness.next()%100 < mitigation.accuracy,"previous genuine earlier protection move itself lands naturally");
        witness.next();
    }
    const int ticket = move.must_hit ? -1 : witness.next()%100;
    const bool hit = ticket < move.accuracy;
    if (hit) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,reduced ? Action::SelectSkill : swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int base = ctx.ws.guard_detect_damage[kFoe], red = hp-target.hp();
    const int lift = hit ? floor : 0;
    CHECK_EQ(red,std::max(reduced ? base/2 : base,lift),"actual original FLOOR lifts post-reduction red without capping high red");
    CHECK(ctx.roundCount == round+1 && (red > 0) == hit && ctx.ws.damage_floor[kOwner] == lift &&
              ctx.ws.raw_attack_damage[kOwner] == base && pp-move.pp == 1 && opp_pp-mitigation.pp == int(reduced) &&
              own_hp-pet(ctx,kOwner).hp() == ctx.ws.raw_attack_damage[kFoe] && ctx.is_second_mover(kOwner) == reduced &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"stage sample, natural hit, finite PP, actual reciprocal red and real action order agree");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),int(hit),"true floor result lands as one normal HP event, with no event on a natural miss");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp,"actual new target pays its own differently selected floor damage");
    std::cout << "135: move=" << move.id << " hit=" << ticket << " base=" << base << " real red=" << red << std::endl;
    return {ticket,base,red,lift};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), high(fixture(450),1234u), second(fixture(170,true),1234u), missed(fixture(),14u);
    const auto first = strike(mother,0), ref = strike(direct,0), strong = strike(high,0), mitigated = strike(second,0,true), miss = strike(missed,0);
    CHECK(first == ref && first.base < 150 && first.red == 150 && strong.base > 150 && strong.red == strong.base &&
              mitigated.base > 150 && mitigated.base/2 < 150 && mitigated.red == 150 && miss.ticket == 98 && miss.red == 0,
          "true low, high, reduced and missed original hits separate the floor from cap or synthetic threshold cases");
    const auto& root = mother.context();
    const int hp = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"actual initial real floor touched exact HP and native workspace in independent fight");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),hp,"135 clone retains the actual floor uplift on the original target");
    parked.matches(replay,"real floor input and separate landed result survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto alternate_hit = strike(*sibling,1,false,true);
    CHECK(alternate_hit.red == 80 && alternate_hit.base < 80,"true replacement receives original finite lower floor of the different genuine carrier");
    const Exact alternate(other);
    for (int slot : {2,1}) {
        const Exact before(direct.context());
        const auto actual = strike(*fork,slot);
        CHECK(actual.floor == (slot == 2 ? 0 : 80),"actual floor resets before a plain attack and is written only by the different original carrier");
        before.matches(direct.context(),"true cloned floor cannot advance independent play");
        const auto expected = strike(direct,slot);
        CHECK(actual == expected,"independent real hit pays exact same red and floor amount");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, buckets, RNG and complete tape match");
        parked.matches(root,"real future floor cannot alter original physical HP debit");
        alternate.matches(other,"the actual separate target remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
