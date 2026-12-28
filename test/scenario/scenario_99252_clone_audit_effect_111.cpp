// Real 11977 and 34265 retain native 111's fixed 200, separate from red.
// A genuinely low original target shows the early fixed segment can defeat.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kSpecial = 11977, kPhysical = 34265, kBasic = 10037, kWard = 21509;
constexpr int kMax = 6500, kFixed = 200;
constexpr unsigned kSeed = 1234u, kMiss = 14u;

std::array<SeerRobot,2> fixture(bool immune=false,bool low=false) {
    const auto owner = scenario::make_pet(1,"fixed caster",{kSpecial,kPhysical,kBasic,kBasic,kBasic},200,220,6800);
    const auto foe = scenario::make_pet(2,"fixed target",{kWard,kBasic,kBasic,kBasic,kBasic},immune ? 250 : 140,180,low ? 150 : kMax);
    const auto reserve = scenario::make_pet(3,"fixed reserve",{kWard,kBasic,kBasic,kBasic,kBasic},140,180,7400);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

struct Hit { int accuracy, variance, raw, red, fixed; bool operator==(const Hit&) const = default; };

Hit attack(auto& game,int index,bool immune=false,bool swap=false,bool lethal=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[index];
    const int target_slot = swap ? 1 : ctx.on_stage[kFoe];
    const auto& victim = ctx.seerRobot[kFoe].elfPets[target_slot];
    check_native(move,111,{});
    CHECK(move.id == (index == 0 ? kSpecial : kPhysical) && move.type == (index == 0 ? SkillType::Special : SkillType::Physical) &&
              move.power == (index == 0 ? 60 : 130) && move.accuracy == (index == 0 ? 100 : 95) && !move.must_hit &&
              move.maxPP == (index == 0 ? 15 : 10) && move.priority == 0 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),
          "both complete native carriers keep their original accuracy, power, category and finite PP");
    if (immune) check_native(victim.skills[0],170,{8});
    const int pp = move.pp, hp = victim.hp(), round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100;
    const bool lands = accuracy < move.accuracy;
    const int variance = lands ? 217+witness.next()%39 : -1;
    submit(game,kOwner,Action::SelectSkill,index);
    submit(game,kFoe,swap ? Action::ChoosePet : (immune ? Action::SelectSkill : Action::Skip),swap ? 1 : 0);
    if (lethal) {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.current_player_id_ == kFoe &&
                  ctx.is_death_registered(kFoe,target_slot) && victim.hp() == 0,
              "actual early fixed damage finishes the real low-health lead before any landed red");
    } else {
        fresh_decision(ctx);
        CHECK_EQ(ctx.roundCount,round+1,"ordinary real nonlethal choices advance to the next round");
    }
    const int raw = ctx.ws.raw_attack_damage[kOwner], red = lands && !immune && !lethal ? raw : 0;
    const int fixed = lands && !immune ? std::min(kFixed,hp) : 0;
    CHECK(move.pp == pp-1 && ctx.on_stage[kFoe] == target_slot && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              hp-victim.hp() == red+fixed,"exact original red and fixed losses, raw accuracy and finite PP agree with actual output");
    std::vector<int> sequence;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type != (immune ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE) || e.target != kFoe) return false;
        if (e.damage_kind == int(DamageKind::FIXED)) {
            CHECK(e.amount == (immune ? kFixed : fixed),"actual fixed event is flat 200 or is explicitly capped by remaining HP");
        } else {
            CHECK(e.damage_kind == int(DamageKind::NORMAL) && e.actor == kOwner && e.amount == raw,
                  "later genuine red event is separate from native fixed and can be independently blocked");
        }
        sequence.push_back(e.damage_kind);
        return false;
    });
    std::vector<int> expected;
    if (lands) expected.push_back(int(DamageKind::FIXED));
    if (lands && !lethal) expected.push_back(int(DamageKind::NORMAL));
    CHECK(sequence == expected,"true early fixed, ordinary later red, immunity, lethal and miss paths are distinct");
    std::cout << "111: move=" << move.id << " target=" << target_slot << " roll=" << accuracy << " raw=" << raw
              << " red=" << red << " fixed=" << fixed << " lethal=" << lethal << std::endl;
    return {accuracy,variance,raw,red,fixed};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), warded(fixture(true),kSeed), killed(fixture(false,true),kSeed), missed(fixture(),kMiss);
    const auto first = attack(mother,0), blocked = attack(warded,0,true), fatal = attack(killed,0,false,false,true), miss = attack(missed,1);
    CHECK(first == attack(direct,0) && first.fixed == kFixed && first.red > 0 && blocked.raw == first.raw &&
              blocked.red == 0 && blocked.fixed == 0 && fatal.fixed == 150 && fatal.red == 0 && miss.accuracy >= 95 && miss.fixed == 0,
          "real special carrier, true dual immunity, pre-red lethal and natural physical miss all have distinct original outcomes");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original special hit yields the same genuine legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kMax-first.red-first.fixed,"111 clone retains the actual separate fixed damage debit");
    parked.matches(replay,"the real fixed, red, PP, stages, timing buckets, RNG and tape have been copied");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto replacement = attack(*sibling,1,false,true);
    CHECK(other.on_stage[kFoe] == 1 && replacement.fixed == kFixed && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "real replacement takes the same flat amount without touching original HP");
    const Exact alternate(other);
    for (int index : {1,0}) {
        const Exact prior(direct.context());
        const auto actual = attack(*fork,index);
        prior.matches(direct.context(),"the copied real skill cannot advance straight play");
        CHECK(actual == attack(direct,index),"same genuinely selected original skill reproduces exact fixed and red results");
        if (index == 1) CHECK(actual == replacement && cursor(replay) == cursor(other),"actual replacement remains separate despite the same real attack result");
        Exact(direct.context()).matches(replay,"real continued HP, PP, stages, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"the original dealt amount and decision stay isolated");
        alternate.matches(other,"the genuine other target remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
