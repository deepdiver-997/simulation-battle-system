// Original 13150 and 14943 calculate pink from the actual current caster HP,
// after a real earlier attack and independently of the target's maximum HP.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kTen = 13150, kFifteen = 14943, kHeal = 20309, kBasic = 10037;
constexpr int kWound = 19781, kNeutral = 20050, kWard = 21509, kMax = 6200, kReserveMax = 7400, kFoeMax = 12000;

std::array<SeerRobot,2> fixture() {
    const auto own = std::array{kTen,kFifteen,kHeal,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"current-HP caster",own,150,220,kMax);
    const auto reserve = scenario::make_pet(2,"current-HP reserve",own,140,220,kReserveMax);
    const auto foe = scenario::make_pet(3,"current-HP target",{kWound,kNeutral,kWard,kBasic,kBasic},250,350,kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual submitted actions advance the original FSM one round");
}

struct Hit { int roll,basis,raw,red,pink; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,int foe_slot) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& foe = pet(ctx,kFoe);
    const auto& own = caster.skills[slot];
    const auto& other = foe.skills[foe_slot];
    const int percent = slot == 0 ? 10 : 15;
    check_native(own,192,{percent});
    CHECK(own.id == (slot == 0 ? kTen : kFifteen) && own.type == SkillType::Physical && own.power == 150 && own.priority == 0 &&
              own.maxPP == 5 && own.accuracy == 95 && !own.must_hit && own.carryEffects.empty(),"two original full carrier attacks retain natural accuracy and actual finite PP");
    if (foe_slot == 0) check_native(other,93,{100,250});
    else check_native(other,foe_slot == 1 ? 48 : 170,{foe_slot == 1 ? 5 : 8});
    CHECK((other.must_hit && other.priority == 0 && other.id == std::array<int,3>{kWound,kNeutral,kWard}[foe_slot]),"genuine earlier selected move has no accuracy lottery");
    const int start_hp = caster.hp(), target_hp = foe.hp(), pp = own.pp, opp_pp = other.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (foe_slot == 0) witness.next();
    const int roll = witness.next()%100;
    const bool hit = roll < own.accuracy;
    if (hit) witness.next();
    turn(game,Action::SelectSkill,slot,Action::SelectSkill,foe_slot);
    const int basis = caster.hp(), raw = ctx.ws.raw_attack_damage[kOwner];
    const int declared = hit ? basis*percent/100 : 0;
    const int red = hit && foe_slot != 2 ? raw : 0, pink = foe_slot == 2 ? 0 : declared;
    CHECK(ctx.is_second_mover(kOwner) && own.pp == pp-1 && other.pp == opp_pp-1 && basis > 0 && target_hp-foe.hp() == red+pink &&
              start_hp-basis == (foe_slot == 0 ? 250+ctx.ws.raw_attack_damage[kFoe] : 0) && (raw > 0) == hit &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual post-hit current HP determines pink separately from normal red and both real finite PP uses");
    std::vector<int> sequence;
    count_events(ctx,from,[&](const auto& e) {
        if (e.actor != kOwner || e.target != kFoe || e.type != (foe_slot == 2 ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE)) return false;
        if (e.damage_kind == int(foe_slot == 2 ? DamageKind::PERCENT : DamageKind::PERCENT_VALUE)) {
            CHECK_EQ(e.amount,declared,"actual independent percent debit or its real immunity uses current caster HP");
        } else {
            CHECK(e.damage_kind == int(DamageKind::NORMAL) && e.amount == raw,"actual original later ordinary red equals native raw value");
        }
        sequence.push_back(e.damage_kind);
        return false;
    });
    const std::vector<int> expected = hit ? std::vector{int(foe_slot == 2 ? DamageKind::PERCENT : DamageKind::PERCENT_VALUE),int(DamageKind::NORMAL)} : std::vector<int>{};
    CHECK(sequence == expected,"actual early current-HP pink precedes normal red, while miss has neither");
    std::cout << "192: move=" << own.id << " roll=" << roll << " caster hp=" << basis << " red=" << red << " pink=" << pink << std::endl;
    return {roll,basis,raw,red,pink};
}

void heal(auto& game) {
    const auto& ctx = game.context();
    const auto& heal_move = pet(ctx,kOwner).skills[2];
    check_native(heal_move,43,{3});
    const int hp = pet(ctx,kOwner).hp(), pp = heal_move.pp;
    const auto rng = cursor(ctx);
    turn(game,Action::SelectSkill,2);
    CHECK(hp < kMax && pet(ctx,kOwner).hp() == kMax && ctx.ws.last_heal_amount[kOwner] == kMax-hp &&
              heal_move.pp == pp-1 && cursor(ctx) == rng,"actual original heal restores the current basis to maximum without replacing any RNG draw");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), healthy(fixture(),1234u), shield(fixture(),1234u), missed(fixture(),14u);
    const auto first = cast(mother,0,0), reference = cast(direct,0,0), max = cast(healthy,0,1), blocked = cast(shield,0,2), miss = cast(missed,0,1);
    CHECK(first == reference && first.basis < kMax && first.pink == first.basis/10 && first.pink < max.pink && max.pink == kMax/10 &&
              max.raw == blocked.raw && blocked.red == 0 && blocked.pink == 0 && miss.roll == 98 && miss.pink == 0,
          "true incoming wound, full health, real dual immunity and natural miss each retain different real accounting");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"original wounded caster and target HP with genuine pink agree across independent play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kFoeMax-first.red-first.pink,"192 clone retains actual current-caster-HP pink debit");
    parked.matches(replay,"successful clone copies the non-default current basis and landed early pink");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].hp() == first.basis,"genuine switch retains the original wounded HP only on its benched pet");
    const auto switched = cast(*sibling,1,1);
    CHECK(switched.basis == kReserveMax && switched.pink == kReserveMax*15/100,"real fresh reserve uses its own current HP rather than old caster's wound or the target's max");
    const Exact alternate(other);
    for (int slot : {1,0}) {
        const Exact before(direct.context());
        const auto a = cast(*fork,slot,1);
        if (slot == 1) CHECK(a.raw == switched.raw && a.roll == switched.roll && a.pink < switched.pink && cursor(replay) == cursor(other),
                             "actual same native attack and draw yield different pink only for the different current caster HP");
        else CHECK(a.pink == kMax/10,"actually healed caster again deals the original full-health current percentage");
        before.matches(direct.context(),"copied real current-HP attack does not advance independent battle");
        const auto b = cast(direct,slot,1);
        CHECK(a == b,"matched natural attacks preserve exact pink, red and basis");
        if (slot == 1) {
            heal(*fork);
            heal(direct);
        }
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, buckets, RNG and tape match");
        parked.matches(root,"actual recovery and red do not change the original wound");
        alternate.matches(other,"the genuine switched caster remains independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
