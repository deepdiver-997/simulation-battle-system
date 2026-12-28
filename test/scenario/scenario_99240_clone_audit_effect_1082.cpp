// Real 32514 [1082:300,30] runs before the red ledger is populated.
// The existing handler thus adds native pink even when later red exceeds 300.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 32514, kWard = 21509, kBasic = 10037, kPink = 2400, kFoeMax = 12000;
constexpr unsigned kSeed = 1234u, kMiss = 14u;

std::array<SeerRobot,2> fixture(bool strong,bool fast_ward=false) {
    const auto owner = scenario::make_pet(1,"pre-red pink caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,strong ? 470 : 100,8000);
    const auto foe = scenario::make_pet(2,"pre-red pink target",{kWard,kBasic,kBasic,kBasic,kBasic},fast_ward ? 250 : 140,170,kFoeMax);
    const auto reserve = scenario::make_pet(3,"pre-red pink reserve",{kWard,kBasic,kBasic,kBasic,kBasic},140,170,15000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,int slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real round execution advances to the next legal decision");
}

struct Hit { int accuracy, variance, raw, red, pink; bool operator==(const Hit&) const = default; };

Hit attack(auto& game,int slot,bool immune=false,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int target_slot = swap ? 1 : ctx.on_stage[kFoe];
    const auto& target = ctx.seerRobot[kFoe].elfPets[target_slot];
    if (slot == 0) {
        check_native(move,1082,{300,30});
        const auto& branch = move.effectBranches().at(SkillExecResult::HIT).front();
        CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 150 && !move.must_hit && move.accuracy == 95 &&
                  move.maxPP == 5 && move.priority == 0 && move.critical_strike_rate == 0.0f && move.carryEffects.empty() &&
                  branch.registerState == State::BATTLE_FIRST_SKILL_EFFECT,
              "use full original physical 32514 with the real native effect before the red ledger");
    }
    if (immune) check_native(target.skills[0],170,{8});
    const int pp = move.pp, hp = target.hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = move.must_hit ? -1 : witness.next()%100;
    const bool lands = accuracy < move.accuracy;
    const int variance = lands ? 217+witness.next()%39 : -1;
    turn(game,slot,swap ? Action::ChoosePet : (immune ? Action::SelectSkill : Action::Skip),swap ? 1 : 0);
    const int raw = ctx.ws.raw_attack_damage[kOwner], red = lands && !immune ? raw : 0;
    const int pink = lands && !immune && slot == 0 ? kPink : 0;
    CHECK(move.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && ctx.on_stage[kFoe] == target_slot &&
              hp-target.hp() == red+pink && (!lands || raw > 0),"original finite PP and natural hit/variance give genuine red plus pink HP deltas");
    const int pink_kind = int(immune ? DamageKind::PERCENT : DamageKind::PERCENT_VALUE);
    std::vector<int> damage;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type != (immune ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE) ||
            e.actor != kOwner || e.target != kFoe) return false;
        if (e.damage_kind == pink_kind) {
            CHECK(e.amount == kPink && e.state == int(immune ? State::BATTLE_SECOND_SKILL_EFFECT : State::BATTLE_FIRST_SKILL_EFFECT),
                  "real pink is emitted from the original earlier skill-effect phase");
        } else {
            CHECK(e.damage_kind == int(DamageKind::NORMAL) && e.amount == raw,"actual red amount follows the pink in a separate damage phase");
        }
        damage.push_back(e.damage_kind);
        return false;
    });
    std::vector<int> expected;
    if (lands && slot == 0) expected.push_back(pink_kind);
    if (lands) expected.push_back(int(DamageKind::NORMAL));
    CHECK(damage == expected,"actual event tape separates early percent damage from later red, including both true immunities");
    std::cout << "1082: slot=" << target_slot << " accuracy=" << accuracy << " variance=" << variance << " raw=" << raw
              << " red=" << red << " pink=" << pink << std::endl;
    return {accuracy,variance,raw,red,pink};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(true),kSeed), direct(fixture(true),kSeed), low(fixture(false),kSeed);
    Source immunity(fixture(true,true),kSeed), missed(fixture(true),kMiss);
    const auto high = attack(mother,0), weak = attack(low,0), blocked = attack(immunity,0,true), no_hit = attack(missed,0);
    CHECK(high == attack(direct,0) && high.red >= 300 && weak.red > 0 && weak.red < 300 && high.pink == weak.pink &&
              high.accuracy == weak.accuracy && high.variance == weak.variance && blocked.raw == high.raw && blocked.pink == 0 &&
              no_hit.accuracy >= 95 && no_hit.pink == 0,
          "existing pre-ledger behavior gives the same pink below and above final threshold; true immunity and miss remain distinct");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual red and early percent attack reach matching decisions");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kFoeMax-high.red-high.pink,"1082 clone retains the actual early percent HP debit");
    parked.matches(replay,"genuine early pink, red ledger, finite PP and actual tape survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto switched = attack(*sibling,0,false,true);
    CHECK(switched.pink == kPink && other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "a genuinely chosen larger replacement still takes pink based on the original caster's max HP only");
    const Exact alternate(other);
    for (const int slot : {0,1}) {
        const Exact before(direct.context());
        const auto result = attack(*fork,slot);
        before.matches(direct.context(),"actual replay attack leaves independent state unchanged");
        CHECK(result == attack(direct,slot),"matching genuine attacks give matching separate HP segments and draws");
        if (slot == 0) CHECK(result == switched && cursor(replay) == cursor(other),"same natural rolls remain isolated across actual target slots");
        Exact(direct.context()).matches(replay,"matching HP, PP, stages, raw timers, RNG, buckets and tape");
        parked.matches(root,"later actual red and percent damage cannot advance the source");
        alternate.matches(other,"later actual inputs cannot affect the replacement lane");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
