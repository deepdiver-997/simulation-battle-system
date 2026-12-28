// Real 37002 and 35893 add different amounts of power per whole ten percent
// of genuinely missing HP. Preserve the real variable-power variance reroll.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kSpecial = 37002, kPhysical = 35893, kHeal = 20309, kBasic = 10037, kPower = 130;
constexpr unsigned kSeed = 3u;

std::array<SeerRobot,2> fixture(bool crosses) {
    const std::array<int,5> moves{kSpecial,kPhysical,kHeal,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"missing HP caster",moves,200,220,crosses ? 4900 : 6500);
    const auto reserve = scenario::make_pet(2,"missing HP reserve",moves,200,220,6800);
    const auto foe = scenario::make_pet(3,"missing HP probe",{kBasic,kBasic,kBasic,kBasic,kBasic},140,1100,6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int max_hp(const ElfPet& elf) { return elf.numericalBase[NumericalPropertyIndex::HP]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"the actual choices advance one legal decision");
}

int wound(auto& game) {
    const auto& ctx = game.context();
    const int before = pet(ctx,kOwner).hp(), pp = pet(ctx,kFoe).skills[0].pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::Skip,0,Action::SelectSkill);
    const int red = before-pet(ctx,kOwner).hp();
    CHECK(red > 0 && pet(ctx,kOwner).hp() > 0 && red == ctx.ws.raw_attack_damage[kFoe] &&
              pet(ctx,kFoe).skills[0].pp == pp-1 && ctx.rng().draw_count() == draws+1,
          "genuine red produces actual missing HP and consumes real PP and variance");
    return red;
}

struct Hit { int accuracy, initial_variance, variance, power, red; bool operator==(const Hit&) const = default; };

Hit attack(auto& game,int slot,int steps) {
    const auto& ctx = game.context();
    const auto& source = pet(ctx,kOwner);
    const auto& move = source.skills[slot];
    const int per = slot == 0 ? 20 : 15;
    check_native(move,1652,{10,per});
    CHECK(move.id == (slot == 0 ? kSpecial : kPhysical) && move.type == (slot == 0 ? SkillType::Special : SkillType::Physical) &&
              move.power == kPower && move.accuracy == 95 && !move.must_hit && move.priority == 0 && move.maxPP == 10 &&
              move.critical_strike_rate == 0.0f && move.carryEffects.empty(),"both actual carriers preserve original props and finite PP");
    const int lost = max_hp(source)-source.hp();
    CHECK_EQ(lost*100/(max_hp(source)*10),steps,"real missing HP occupies the intended whole-step bracket");
    const int pp = move.pp, hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int roll = witness.next()%100, initial = 217+witness.next()%39;
    CHECK(roll < move.accuracy,"natural original accuracy succeeds");
    const int variance = steps > 0 ? 217+witness.next()%39 : initial;
    turn(game,Action::SelectSkill,slot);
    const int red = hp-pet(ctx,kFoe).hp(), power = ctx.ws.skill_power_view[kOwner].value;
    CHECK(power == kPower+per*steps && red > 0 && ctx.ws.raw_attack_damage[kOwner] == red && move.pp == pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && !ctx.crit_happened[kOwner],
          "genuine power view matches the carrier's bracket; only a rewrite triggers real extra variance");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"actual red confirms the genuine sampled damage from the effective power");
    std::cout << "1652: move=" << move.id << " lost=" << lost << " steps=" << steps << " accuracy=" << roll
              << " variance=" << variance << " power=" << power << " red=" << red << std::endl;
    return {roll,initial,variance,power,red};
}

void refill(auto& game) {
    const auto& ctx = game.context();
    const auto& elf = pet(ctx,kOwner);
    const auto& heal = elf.skills[2];
    check_native(heal,43,{3});
    const int missing = max_hp(elf)-elf.hp(), pp = heal.pp;
    const auto rng = cursor(ctx);
    CHECK(heal.id == kHeal && missing > 0 && missing <= max_hp(elf)/3,"actual earlier damage can be fully refilled by real 20309");
    turn(game,Action::SelectSkill,2);
    CHECK(heal.pp == pp-1 && ctx.ws.last_heal_amount[kOwner] == missing && elf.hp() == max_hp(elf) && cursor(ctx) == rng,
          "the full-health counter-lane is reached by actual finite-PP recovery, not by setting HP");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and true RNG draws differ");
    }
};

void test() {
    Source mother(fixture(true),kSeed), direct(fixture(true),kSeed), below(fixture(false),kSeed);
    const int received = wound(mother);
    CHECK_EQ(wound(direct),received,"independent real wound is identical");
    CHECK_EQ(wound(below),received,"same actual red leaves different whole-step fractions of real max HP");
    const auto first = attack(mother,0,1), plain = attack(below,0,0);
    CHECK(first == attack(direct,0,1) && first.accuracy == plain.accuracy && first.initial_variance == plain.initial_variance &&
              first.power == kPower+20 && plain.power == kPower && first.red > plain.red &&
              mother.context().rng().draw_count() == below.context().rng().draw_count()+1,
          "same original first rolls, but only a real lost-HP step triggers the extra power and variance");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real wound and power calculation yield same legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.skill_power_view[kOwner].value,kPower+20,"1652 clone retains the actual missing-HP power view");
    parked.matches(replay,"the actual wound, power, red, finite PP, stages, timers and tape survive");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1);
    attack(*sibling,0,0);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp(),
          "a real healthy replacement uses real base power rather than inheriting the wounded slot's bonus");
    const Exact alternate(other);
    const auto paired = [&](auto apply) {
        const Exact before(direct.context());
        apply(*fork);
        before.matches(direct.context(),"actual replay cannot advance straight play");
        apply(direct);
        Exact(direct.context()).matches(replay,"matching real HP, PP, stages, raw timers, buckets, RNG and tape");
        parked.matches(root,"this action cannot change the source's wound or effective power");
        alternate.matches(other,"this action cannot change the true alternate healthy user");
    };
    paired([](auto& game) { wound(game); });
    paired([](auto& game) { attack(game,1,2); });
    paired([](auto& game) { refill(game); });
    paired([](auto& game) { attack(game,0,0); });
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
