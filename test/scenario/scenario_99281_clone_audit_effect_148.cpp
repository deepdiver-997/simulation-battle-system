// Complete 12832 lowers actual later-mover Speed; complete 12686 uses a separate 50% gate.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kSpeed = 4, kAccuracy = 5;
constexpr int kSlow = 12832, kChance = 12686, kMiss = 12882, kWard = 20050, kBasic = 10037;

std::array<SeerRobot,2> fixture(bool early=false) {
    const auto own = scenario::make_pet(1,"later-mover drop caster",{kSlow,kChance,kMiss,kBasic,kBasic},200,220,6800);
    const auto moves = std::array{kWard,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"later-mover drop target",moves,early ? 190 : 250,180,7600);
    const auto reserve = scenario::make_pet(2,"fresh speed replacement",moves,250,180,7600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

struct Hit { int ticket,roll,red,delta; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool second) {
    const auto& ctx = game.context();
    const auto& attack = pet(ctx,kOwner).skills[slot];
    const auto& witness_move = pet(ctx,kFoe).skills[0];
    const int stat = std::array{kSpeed,kAccuracy,0}[slot], chance = slot == 0 ? 100 : 50, loss = slot == 1 ? 2 : 1;
    check_native(attack,148,{stat,chance,-loss});
    check_native(witness_move,48,{5});
    CHECK(attack.id == (std::array{kSlow,kChance,kMiss}[slot]) && attack.type == SkillType::Physical &&
              attack.power == (std::array{100,90,125}[slot]) && attack.accuracy == (std::array{100,100,95}[slot]) &&
              !attack.must_hit && attack.priority == 0 && attack.maxPP == (std::array{10,15,5}[slot]) &&
              attack.carryEffects.empty() && witness_move.must_hit && witness_move.priority == 0,
          "real carriers keep the original hit, order, argument and finite PP metadata");
    const int round = ctx.roundCount, level = ctx.ability_levels[kFoe][stat], hp = pet(ctx,kFoe).hp();
    const int pp = attack.pp, opp_pp = witness_move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = witness.next()%100;
    const bool hit = ticket < attack.accuracy;
    const int roll = hit && second && chance < 100 ? witness.next()%100 : -1;
    if (hit) witness.next();
    const int delta = hit && second && (chance == 100 || roll < chance) ? -loss : 0;
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::SelectSkill,0);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(ctx.roundCount == round+1 && ctx.is_second_mover(kOwner) == second && (red > 0) == hit && hp-pet(ctx,kFoe).hp() == red &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && attack.pp == pp-1 && witness_move.pp == opp_pp-1,
          "true later or earlier hit, natural draw count, real red and original finite PP agree");
    CHECK_EQ(ctx.ability_levels[kFoe][stat],level+delta,"148 applies its real original target raw slot only on a qualifying later hit");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == stat && e.level_after == level-loss && e.level_delta == -loss;
    }),int(delta != 0),"actual native stat loss is recorded by the real target event");
    std::cout << "148: move=" << attack.id << " hit=" << ticket << " gate=" << roll << " red=" << red
              << " second=" << second << " delta=" << delta << std::endl;
    return {ticket,roll,red,delta};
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
        proc(fixture(),65u), rejected(fixture(),1234u), missed(fixture(),14u), no_roll(fixture(true),65u);
    const auto first = cast(mother,0,true), ref = cast(direct,0,true), fast = cast(early,0,false);
    const auto yes = cast(proc,1,true), no = cast(rejected,1,true), miss = cast(missed,2,true), skipped = cast(no_roll,1,false);
    CHECK(first == ref && first.delta == -1 && fast.delta == 0 && first.red == fast.red && cursor(mother.context()) == cursor(early.context()) &&
              yes.roll == 9 && yes.delta == -2 && no.roll == 52 && no.delta == 0 && miss.ticket == 98 && miss.roll == -1 && miss.red == 0 &&
              skipped.ticket == yes.ticket && skipped.roll == -1 && skipped.delta == 0,
          "actual RNG distinguishes later success, later failure, natural miss and early hit without a chance draw");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent true initial later hit applies the same actual Speed drop");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kFoe][kSpeed],-1,"148 clone retains the actual native later-mover Speed drop");
    parked.matches(replay,"real cloned drop retains stages, prior damage and RNG");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::Skip);
    submit(*sibling,kFoe,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && other.ability_levels[kFoe][kSpeed] == 0 &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp() && cursor(other) == cursor(root),
          "genuine replacement clears the former target's applied Speed drop without advancing RNG");
    const auto alternate_hit = cast(*sibling,0,true);
    const Exact alternate(other);
    for (int i=0; i<2; ++i) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,i,false);
        if (i == 0) CHECK(actual.delta == 0 && actual.ticket == alternate_hit.ticket && alternate_hit.delta == -1 &&
                              cursor(replay) == cursor(other),"old actual Speed drop flips same-priority order, unlike actual fresh replacement");
        before.matches(direct.context(),"actual copied action cannot advance independent play");
        const auto expected = cast(direct,i,false);
        CHECK(actual == expected,"real same-seed successor has identical natural outcome");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"continuing real native attacks cannot mutate parked source");
        alternate.matches(other,"the genuine different target branch remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
