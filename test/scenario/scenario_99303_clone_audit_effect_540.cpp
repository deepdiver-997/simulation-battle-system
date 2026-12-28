// Full popular 32177 keeps both 871 floor and 723 priority bridge.
// The original later-mover clause only makes subsequent true attacks critical.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 540, kFull = 32177, kShort = 16468, kLong = 30070;
constexpr int kBasic = 10037, kFast = 11043;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture(int attack=680) {
    const auto party = std::array{kFull,kShort,kLong,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual later-mover critical caster",party,200,attack,7400);
    const auto reserve = scenario::make_pet(1,"genuine fresh critical-free replacement",party,200,attack,7400);
    const auto foe = scenario::make_pet(2,"actual opposing priority witness",{kFast,kBasic,kBasic,kBasic,kBasic},140,180,13800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* active(const BattleContext& ctx,int start,int rounds) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *node.getEffect();
        const auto cast = pet(ctx,kOwner).skills[1].effectBranches().at(SkillExecResult::HIT).front().effect.logic;
        CHECK(!found && node.owner() == kOwner && node.source_id_ == kEffect && node.getTriggerState() == kTiming &&
                  node.scope_ == EffectScope::ON_STAGE && node.getRegisteredRound() == start && node.getDurationRounds() == rounds && !node.once_ &&
                  e.logic == cast && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector({kOwner,kFoe,rounds}) &&
                  e.args.owned_vec_offsets == std::vector({0}) && e.args.owned_vec_sizes == std::vector({3}),
              "actual later-only node retains its original next-round source, owner, exact active shape and stage epoch");
        found = &node;
    }
    return found;
}

void open(Source& game,int slot,bool later,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& foe = pet(ctx,kFoe).skills[later ? 0 : 1];
    const int rounds = slot == 2 ? 2 : 1;
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        const auto ids = std::array{871,kEffect,723};
        const auto args = std::array{std::vector{kOwner,kFoe,2,280},std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,1,3}};
        CHECK(hit.size() == ids.size(),"full popular original attack retains every native effect");
        for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                             EffectFactory::is_clone_audited(hit[i].effect),"authentic native companions and all original owned integers stay together");
    } else check_native(move,kEffect,{rounds});
    CHECK(move.id == (std::array{kFull,kShort,kLong}[slot]) && move.type == SkillType::Physical &&
              move.accuracy == 95 && !move.must_hit && move.maxPP == 5 && move.priority == 0 && move.critical_strike_rate == 0 &&
              move.carryEffects.empty() && foe.id == (later ? kFast : kBasic) && foe.must_hit,
          "both genuine priority paths use original unforced carrier hit odds and finite PP");
    const int hp = pet(ctx,kFoe).hp(), own_hp = pet(ctx,kOwner).hp(), pp = move.pp, foe_pp = foe.pp, round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    if (later) witness.next();
    CHECK((witness.next()%100 >= move.accuracy) == miss,"the real original carrier consumes exact natural accuracy");
    if (!miss) witness.next();
    if (!later) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::SelectSkill,later ? 0 : 1);
    fresh_decision(ctx);
    const bool armed = later && !miss;
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(ctx.roundCount == round+1 && ctx.is_second_mover(kOwner) == later && pp-move.pp == 1 && foe_pp-foe.pp == 1 &&
              (red > 0) == !miss && hp-pet(ctx,kFoe).hp() == red && own_hp-pet(ctx,kOwner).hp() == ctx.ws.raw_attack_damage[kFoe] &&
              !ctx.crit_happened[kOwner] && ctx.ws.must_crit[kOwner] == armed && bool(active(ctx,round+1,rounds)) == armed &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "genuine later hit sets future critical state, but native current crit lookup already happened and natural miss/preempt does not arm");
}

struct Hit { int base,red,priority; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,bool crit,bool earlier,int floor, int foe_priority) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[3];
    const auto& foe = pet(ctx,kFoe).skills[0];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.critical_strike_rate == 0 && move.effectBranches().empty() &&
              foe.id == kFast && foe.must_hit && foe.priority == 1,"genuine no-crit ordinary attack and native +1 opponent remain untouched");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), own_hp = pet(ctx,kOwner).hp(), pp = move.pp, foe_pp = foe.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next();
    witness.next();
    submit(game,kOwner,Action::SelectSkill,3);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp(), base = ctx.ws.guard_detect_damage[kFoe];
    CHECK(ctx.crit_happened[kOwner] == crit && ctx.ws.must_crit[kOwner] == crit && red > 0,
          "540 copied later-mover bridge produces a real original critical on the following attack");
    CHECK(ctx.roundCount == round+1 && red == std::max(base,floor) && ctx.ws.damage_floor[kOwner] == floor &&
              ctx.ws.raw_attack_damage[kOwner] == base && own_hp-pet(ctx,kOwner).hp() == ctx.ws.raw_attack_damage[kFoe] &&
              ctx.ws.preemptive_level[kFoe] == foe_priority && ctx.is_second_mover(kOwner) != earlier && pp-move.pp == 1 && foe_pp-foe.pp == 1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual original damage floor, priority route, critical and rollback are distinct in real red and RNG");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"real native critical or ordinary hit lands the actual normal HP debit");
    std::cout << "540: round=" << round << " earlier=" << earlier << " crit=" << crit << " base=" << base << " red=" << red << std::endl;
    return {base,red,foe_priority};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), small(fixture(60),1234u), early(fixture(),1234u),
        longer(fixture(),1234u), missed(fixture(),2u);
    open(mother,0,true);
    open(direct,0,true);
    open(small,0,true);
    open(early,1,false);
    open(longer,2,true);
    open(missed,0,true,true);
    const auto distinct = strike(small,true,true,280,-2);
    CHECK(distinct.base < 280 && distinct.red == 280,"whole real 871 companion lifts the actual critical red even on the separate weak caster");
    strike(longer,true,false,0,1);
    strike(longer,true,false,0,1);
    strike(longer,false,false,0,1);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"complete genuine later hit replicates all original nodes and native current noncritical outcome");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(active(replay,1,1),"actual cloned earlier fight preserves the original next decision critical node");
    parked.matches(replay,"genuine full co-carrier timers, raw damage, original stages and natural RNG survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !active(other,1,1) && cursor(other) == cursor(root),
          "true replacement discards active stage-local critical node and keeps original RNG path");
    strike(*sibling,false,false,0,1);
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const auto actual = strike(*fork,i == 0,i == 0,i<2 ? 280 : 0,i == 0 ? -2 : 1);
        before.matches(direct.context(),"real copy cannot advance independent red or critical path");
        const auto expected = strike(direct,i == 0,i == 0,i<2 ? 280 : 0,i == 0 ? -2 : 1);
        CHECK(actual == expected,"true critical, original floor and priority expiry match independent continuations");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, levels, raw timers, timing buckets, RNG and tape match");
        parked.matches(root,"copied native crit never advances original parked source");
        alternate.matches(other,"true different same-roster replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
