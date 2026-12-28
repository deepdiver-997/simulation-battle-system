// Real 28635 [871:2,300] creates the original next-two-round floor.
// Only genuinely landed red below 300 is raised; switched and high-red probes contrast.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 871;
constexpr int kMove = 28635, kBasic = 10037;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture(int atk = 160) {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,atk,5500);
    const auto reserve = scenario::make_pet(2,"audit reserve",{kMove,kBasic,kBasic,kBasic,kBasic},200,atk,5500);
    const auto foe = scenario::make_pet(3,"audit target",{kBasic,kBasic,kBasic,kBasic,kBasic},100,160,8500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual choices reach one following decision");
}

const ContinuousEffect* node(const BattleContext& ctx) {
    const auto& rows = ctx.skills_effects.at(kTiming,kOwner);
    const auto it = std::find_if(rows.begin(),rows.end(),[](const auto& x) { return x.second.source_id_ == kEffect; });
    return it == rows.end() ? nullptr : &it->second;
}

void check_window(const BattleContext& ctx,int start) {
    const auto* n = node(ctx);
    CHECK(n && n->owner() == kOwner && n->getTriggerState() == kTiming && n->getRegisteredRound() == start && n->getDurationRounds() == 2 &&
              n->scope_ == EffectScope::ON_STAGE && n->valid_id_ == ctx.round_effect_valid_id[kOwner] && !n->once_ && !n->isExpired(ctx.roundCount),
          "the actual floor exists only in the genuine next-two-round owner runtime bucket");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
    CHECK((e.logic == cast.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector{kOwner,kFoe,300} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
          "the owned floor tick keeps exact function identity and original payload");
}

void prepare(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,kEffect,{2,300});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 95 && !move.must_hit &&
              move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty() && !node(ctx),
          "full real 28635 is the unchanged 95-percent roll, not forced through the hit gate");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next() % 100;
    CHECK(accuracy < move.accuracy,"the original unforced Attribute move naturally hits");
    turn(game,Action::SelectSkill,0,Action::Skip);
    CHECK(move.pp == pp-1 && hp == pet(ctx,kFoe).hp() && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              ctx.ws.damage_floor[kOwner] == 0,
          "original carrier spends finite PP and its real roll, no immediate floor or damage");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kMove;
    }),1,"genuine Attribute execution is recorded");
    check_window(ctx,ctx.roundCount);
}

struct Hit { int raw,red; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,int floor) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[1];
    const int hp = pet(ctx,kFoe).hp(),pp = move.pp;
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty(),"actual ordinary attack has no damage modifiers of its own");
    turn(game,Action::SelectSkill,1,Action::Skip);
    const Hit hit{ctx.ws.raw_attack_damage[kOwner], hp-pet(ctx,kFoe).hp()};
    CHECK_EQ(ctx.ws.damage_floor[kOwner],floor,"871 cloned live runtime node writes its real damage floor");
    CHECK(hit.raw > 0 && hit.red == std::max(hit.raw,floor) && move.pp == pp-1 && ctx.rng().draw_count() == draws+1,
          "actual ordinary red is raised only below the active floor and leaves original PP/variance draws");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == hit.red;
    }),1,"the exact applied red is recorded as real attack damage");
    std::cout << "871: round=" << ctx.roundCount-1 << " raw=" << hit.raw << " floor=" << floor << " red=" << hit.red << std::endl;
    return hit;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG draws");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed),high(fixture(1100),kSeed);
    prepare(mother);
    prepare(direct);
    prepare(high);
    const auto high_hit = strike(high,300);
    CHECK(high_hit.raw > 300 && high_hit.red == high_hit.raw,"a genuine hit already above the active floor is unchanged");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Exact parked(root);
    parked.matches(direct.context(),"independent real casts reach the same live runtime decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay,start);
    parked.matches(replay,"the copied decision materially retains the actual next-round node");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1,Action::SelectSkill);
    CHECK(other.on_stage[kOwner] == 1 && other.round_effect_valid_id[kOwner] != root.round_effect_valid_id[kOwner] &&
              pet(other,kOwner).hp() < pet(root,kOwner).hp(),"real swap invalidates the original slot and real enemy red hits the reserve");
    const auto swapped = strike(*sibling,0);
    CHECK(swapped.raw < 300 && swapped.red == swapped.raw,"ordinary red from the new active caster lacks the old floor");
    const Exact alternate(other);
    parked.matches(root,"the real switch branch cannot mutate the original window");
    parked.matches(replay,"the real switch branch cannot mutate the replay window");
    for (const int floor : {300,300,0}) {
        const Exact before(direct.context());
        const Hit replayed = strike(*fork,floor);
        before.matches(direct.context(),"replay input does not advance independent straight play");
        const Hit straight = strike(direct,floor);
        CHECK(replayed == straight && replayed.raw < 300,"paired true below-floor probes match through real expiry");
        if (replay.roundCount == start+2) {
            CHECK(replayed.raw == swapped.raw && replayed.red > swapped.red && cursor(replay) == cursor(other),
                  "same RNG and same base damage: only the genuine original active slot raises red");
        }
        Exact(direct.context()).matches(replay,"pair matches HP, PP, stages, timers, buckets, RNG and tape");
        parked.matches(root,"main continuation does not alter the source");
        alternate.matches(other,"main continuation does not advance alternate real target");
    }
    CHECK(!node(replay),"natural cleanup removes the original floor node after expiry");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
