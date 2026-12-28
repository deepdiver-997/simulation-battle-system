// Real 13057 and 14128 apply their original distinct later-mover stages.
// True 13115 uses the original separate 50 percent natural roll.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kAttack = 13057, kSpeed = 14128, kChance = 13115, kNeutral = 20050, kBasic = 10037;
constexpr int kAtkSlot = 0, kSpeedSlot = 4;

std::array<SeerRobot,2> fixture(bool first=false) {
    const auto caster = scenario::make_pet(1,"later-mover boost caster",{kAttack,kSpeed,kChance,kBasic,kBasic},200,220,6700);
    const auto moves = std::array{kNeutral,kBasic,kBasic,kBasic,kBasic};
    const auto target = scenario::make_pet(2,"later-mover boost target",moves,first ? 140 : 250,180,7600);
    const auto reserve = scenario::make_pet(3,"later-mover boost reserve",moves,140,180,7600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,empty,empty,empty,empty,empty}),SeerRobot({target,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
struct Hit { int accuracy,roll,red,delta; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool second) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& neutral = pet(ctx,kFoe).skills[0];
    const int stat = slot == 0 ? kAtkSlot : kSpeedSlot;
    check_native(move,186,{stat,slot == 2 ? 50 : 100,1});
    check_native(neutral,48,{5});
    CHECK(move.id == (slot == 0 ? kAttack : slot == 1 ? kSpeed : kChance) && move.type == (slot == 1 ? SkillType::Special : SkillType::Physical) &&
              move.power == (slot == 0 ? 80 : 150) && move.accuracy == (slot == 0 ? 100 : 95) && !move.must_hit &&
              move.maxPP == (slot == 0 ? 15 : 5) && move.priority == 0 && move.carryEffects.empty() && neutral.must_hit && neutral.priority == 0,
          "complete real carriers and actual order witness keep their original flags, categories and finite PP");
    const int before = ctx.ability_levels[kOwner][stat], hp = pet(ctx,kFoe).hp(), pp = move.pp, opp_pp = neutral.pp;
    const int round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100;
    const bool hit = accuracy < move.accuracy;
    const int roll = hit && second && slot == 2 ? witness.next()%100 : -1;
    if (hit) witness.next();
    const int delta = hit && second && (slot != 2 || roll < 50) ? 1 : 0;
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::SelectSkill,0);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(ctx.roundCount == round+1 && ctx.is_second_mover(kOwner) == second && (red > 0) == hit && hp-pet(ctx,kFoe).hp() == red &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && move.pp == pp-1 && neutral.pp == opp_pp-1,
          "genuine order, real red, natural independent probability and finite PP agree exactly");
    CHECK_EQ(ctx.ability_levels[kOwner][stat],before+delta,"real native stage changes only on a qualifying later hit");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == stat && e.level_after == before+1 && e.level_delta == 1;
    }),delta,"actual native boost has its own real stage event and never occurs on early, failed or missed paths");
    std::cout << "186: move=" << move.id << " accuracy=" << accuracy << " chance=" << roll << " raw=" << red
              << " second=" << second << " delta=" << delta << std::endl;
    return {accuracy,roll,red,delta};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), early(fixture(true),1234u),
        chance(fixture(),65u), rejected(fixture(),1234u), missed(fixture(),14u), no_roll(fixture(true),65u);
    const auto first = cast(mother,0,true), independent = cast(direct,0,true), early_result = cast(early,0,false);
    const auto proc = cast(chance,2,true), fail = cast(rejected,2,true), miss = cast(missed,2,true), fast = cast(no_roll,2,false);
    CHECK(first == independent && first.delta == 1 && first.red > early_result.red && early_result.delta == 0 &&
              cursor(mother.context()) == cursor(early.context()) && proc.roll == 9 && proc.delta == 1 && fail.roll == 52 && fail.delta == 0 &&
              miss.accuracy == 98 && miss.roll == -1 && miss.red == 0 && fast.accuracy == proc.accuracy && fast.roll == -1 && fast.delta == 0,
          "genuine same draws isolate original Attack increase, and natural Speed chance fails, succeeds, misses or skips a draw by actual order");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"same actual later hit created the original Attack stage in an independent legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][kAtkSlot],1,"186 clone retains the actual native later-mover Attack increase");
    parked.matches(replay,"actual original degree, RNG, prior red and finite PP survive clone admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::Skip);
    submit(*sibling,kFoe,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp() && cursor(other) == cursor(root),
          "true replacement changes order without touching original wounded target or RNG");
    const auto switched = cast(*sibling,0,false);
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,i == 1 ? 1 : 0,i < 2);
        if (i == 0) CHECK(actual.red > switched.red && actual.accuracy == switched.accuracy && cursor(replay) == cursor(other),
                          "genuine alternative target order omits the new Attack gain while the matched RNG draw stays equal");
        if (i > 0) CHECK(replay.ability_levels[kOwner][kAtkSlot] == 2 && replay.ability_levels[kOwner][kSpeedSlot] == 1,
                         "original late Speed flips next true same-priority move to first and stops further Attack gain");
        before.matches(direct.context(),"actual copy cannot advance independent run");
        const auto expected = cast(direct,i == 1 ? 1 : 0,i < 2);
        CHECK(actual == expected,"independent true native applications and real red agree");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, timing buckets, RNG and tape match");
        parked.matches(root,"later actual red and Speed cannot advance parked source");
        alternate.matches(other,"actual different reserve order remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
