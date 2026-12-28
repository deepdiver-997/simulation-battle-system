// Real 14967 [34:2] at original priority -6 reflects the preceding normal
// red snapshot as a direct HP debit, excluding genuine incoming fixed damage.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 14967, kMixed = 19781, kBoost = 20010, kBasic = 10037;
constexpr int kMax = 8000, kPink = 250;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"red return caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,170,7000);
    const auto foe = scenario::make_pet(2,"red return target",{kMixed,kBoost,kBasic,kBasic,kBasic},140,210,kMax);
    const auto reserve = scenario::make_pet(3,"red return reserve",{kMixed,kBoost,kBasic,kBasic,kBasic},140,210,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,Action::SelectSkill,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"authentic actions reach exactly one next round decision");
}

struct Hit { int red, pink, own_red, returned; bool operator==(const Hit&) const = default; };

Hit reflect(auto& game,bool incoming) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& foe = pet(ctx,kFoe).skills[incoming ? 0 : 1];
    check_native(move,34,{2});
    if (incoming) check_native(foe,93,{100,kPink});
    else check_native(foe,4,{0,100,2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 0 && move.must_hit && move.accuracy == 100 &&
              move.priority == -6 && move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty() && foe.must_hit,
          "complete original reflecting skill has real negative priority, zero base power, hit flags and finite PP");
    const int own_hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp(), pp = move.pp, foe_pp = foe.pp;
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    turn(game,0,Action::SelectSkill,incoming ? 0 : 1);
    CHECK(move.pp == pp-1 && foe.pp == foe_pp-1 && ctx.ws.preemptive_level[kOwner] == -6 && ctx.is_second_mover(kOwner),
          "actual original minus-six priority puts the genuine red producer before the reflector");
    const int red = incoming ? ctx.ws.raw_attack_damage[kFoe] : 0;
    const int pink = incoming ? kPink : 0;
    const int own_red = ctx.ws.raw_attack_damage[kOwner];
    const int returned = foe_hp-pet(ctx,kFoe).hp()-own_red;
    CHECK((!incoming || red > 0) && own_red > 0 && own_red <= 2 && pet(ctx,kOwner).hp() == own_hp-red-pink,
          "true incoming fixed and red wound the caster; even the original zero-base skill deals separate minimum red");
    CHECK_EQ(returned,2*red,"the actual 34 direct return is exactly twice preceding red, never incoming fixed");
    for (const auto kind : {DamageKind::NORMAL,DamageKind::FIXED}) {
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
                   e.damage_kind == int(kind) && e.amount == (kind == DamageKind::NORMAL ? red : pink);
        }),int(incoming),"both true incoming damage segments emit independently in the original tape");
    }
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) return false;
        CHECK(e.damage_kind == int(DamageKind::NORMAL) && e.amount == own_red,
              "only the original minimum red is an outgoing damage event, not the direct return");
        return true;
    }),1,"the true direct HP return has no separate damage event");
    CHECK_EQ(ctx.rng().draw_count(),rng.second+1+int(incoming),"only each actual normal red calculation consumes one variance");
    if (!incoming) CHECK(ctx.ability_levels[kFoe][0] > 0,"authentic attribute alone supplies no usable prior red");
    std::cout << "34: original red=" << red << " other fixed=" << pink << " own red=" << own_red << " direct return=" << returned
              << " draws=" << ctx.rng().draw_count()-rng.second << std::endl;
    return {red,pink,own_red,returned};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and exact RNG draws differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), no_red(fixture(),kSeed);
    const auto first = reflect(mother,true);
    CHECK(first == reflect(direct,true) && reflect(no_red,false).returned == 0,
          "independent genuine received red gives the same exact return, with a real nonred action giving none");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real red and direct returns yield the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kMax-first.own_red-first.returned,"34 clone retains the actual direct reflected HP debit");
    parked.matches(replay,"the actual direct HP loss, red and pink incoming ledger, PP, RNG and tape survive cloning");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,1,Action::ChoosePet,1);
    CHECK(other.on_stage[kFoe] == 1 && pet(other,kFoe).hp() < kMax && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "separately selected original attack lands only on the genuinely switched target");
    const Exact alternate(other);
    for (const bool incoming : {true,false}) {
        const Exact before(direct.context());
        const auto result = reflect(*fork,incoming);
        before.matches(direct.context(),"a real copied choice cannot advance independent straight play");
        CHECK(result == reflect(direct,incoming),"actual matching red and no-red choices reproduce the original return logic");
        Exact(direct.context()).matches(replay,"matching actual HP, PP, abilities, raw timers, timing buckets, RNG and tape");
        parked.matches(root,"later actual turns do not advance the source");
        alternate.matches(other,"later actual turns do not affect the separately attacked replacement");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
