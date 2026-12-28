// Original 34794 doubles genuine positive raw slots independently and saturates at +6.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1177, kFull = 34794, kAttack = 20010, kSpecial = 20043, kGrowl = 20002, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kFull,kAttack,kSpecial,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual two distinct native gains",bar,210,220,7400);
    const auto fresh = scenario::make_pet(2,"actual unboosted replacement",bar,210,220,7400);
    const auto foe = scenario::make_pet(3,"actual negative-level source and target",{kGrowl,kBasic,kBasic,kBasic,kBasic},150,180,14000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,fresh,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void prep(Source& game,bool boosted,bool lowered=false) {
    const auto& ctx = game.context();
    for (int slot : {1,2}) {
        const auto& move = pet(ctx,kOwner).skills[slot];
        check_native(move,4,{slot == 1 ? 0 : 2,100,slot == 1 ? 2 : 1});
        CHECK(move.id == (slot == 1 ? kAttack : kSpecial) && move.must_hit,"genuine original boosts retain true one-slot quantities and hit flags");
        const int pp = move.pp;
        const auto rng = cursor(ctx);
        submit(game,kOwner,boosted ? Action::SelectSkill : Action::Skip,slot);
        submit(game,kFoe,Action::Skip);
        fresh_decision(ctx);
        CHECK(pp-move.pp == int(boosted) && cursor(ctx) == rng,"actual independent native boosts consume own finite PP with no draws");
    }
    if (lowered) {
        const auto& move = pet(ctx,kFoe).skills[0];
        check_native(move,5,{0,100,-1});
        CHECK(move.id == kGrowl && !move.must_hit && move.accuracy == 100,"real independent source of negative raw Attack");
        SbsRng rng(ctx.rng());
        rng.next();
        submit(game,kOwner,Action::Skip);
        submit(game,kFoe,Action::SelectSkill);
        fresh_decision(ctx);
        CHECK(ctx.ability_levels[kOwner][0] == -1 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
              "genuine negative starting level is produced without fabricated state");
    } else CHECK(ctx.ability_levels[kOwner][0] == (boosted ? 2 : 0) && ctx.ability_levels[kOwner][2] == (boosted ? 1 : 0),
                 "original two genuinely independent stage gains have different initial levels");
}

struct Hit { int ticket,red; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int attack_after,int special_after,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,kEffect,{});
    CHECK(move.id == kFull && move.type == SkillType::Physical && !move.must_hit && move.accuracy == 95 && move.maxPP == 10 &&
              move.power == 130 && move.priority == 0 && move.carryEffects.empty(),"original one authentic native move retains finite PP and real original natural accuracy");
    const auto stages = std::to_array(ctx.ability_levels[kOwner]);
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    const int ticket = rng.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"original real natural accuracy witness is not forced");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK((red > 0) == !miss && red == ctx.ws.raw_attack_damage[kOwner] && pp-move.pp == 1 &&
              cursor(ctx) == std::pair(rng.state(),rng.draw_count()) && ctx.ability_levels[kOwner][0] == attack_after &&
              ctx.ability_levels[kOwner][2] == special_after,"real native stages, exact ordinary red, accuracy and finite PP retain original capped behavior");
    for (int i=0; i<6; ++i) {
        const int delta = ctx.ability_levels[kOwner][i]-stages[i];
        CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == i && e.level_delta == delta;
        }),int(delta > 0),"genuine original gain emits exact per-slot amount, capped or negative slots do not emit");
    }
    return {ticket,red};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), missed(fixture(),14u), lowered(fixture(),1234u);
    for (auto* g : {&mother,&direct,&missed}) prep(*g,true);
    prep(lowered,false,true);
    CHECK(cast(mother,4,2) == cast(direct,4,2),"actual original two nonzero raw stages double independently in real games");
    CHECK_EQ(cast(missed,2,1,true).ticket,98,"true original missing attack cannot double real positive slots");
    CHECK(cast(lowered,-1,0).red > 0,"true original hit cannot turn a real negative level positive through doubling");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent native gains and actual red produce an exact original decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][0],4,"1177 clone retains the genuinely doubled physical Attack stage");
    parked.matches(replay,"both independently doubled actual original positive slots survive clone admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][0] == 0 && other.ability_levels[kOwner][2] == 0 && cursor(other) == cursor(root),
          "true new owner naturally has no carried positive stages and consumes no dice on switch");
    const auto neutral = cast(*sibling,0,0);
    const Exact alternate(other);
    for (int special_after : {4,6,6}) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,6,special_after);
        if (special_after == 4) CHECK(actual.ticket == neutral.ticket && actual.red > neutral.red,"same real natural ticket gains amplified output from actual retained stage context, not on real replacement");
        before.matches(direct.context(),"true advancing cloned attack cannot advance independent play");
        CHECK(actual == cast(direct,6,special_after),"original exact upward cap increments and native output match independent recursive replay");
        Exact(direct.context()).matches(replay,"real HP, PP, raw stages, raw timers, buckets, RNG and full tape agree");
        parked.matches(root,"original actual positive stages and original red are untouched by cloned future turns");
        alternate.matches(other,"actual unboosted replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
