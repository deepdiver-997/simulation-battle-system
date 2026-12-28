// Authentic 31002 and 33959 transfer an actually owned positive stage and
// enable the original next-round critical window without a natural crit roll.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1180, kAttack = 0;
constexpr int kPhysical = 31002, kSpecial = 33959, kFollow = 10140, kBoost = 20010, kBasic = 10037;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kPhysical,kSpecial,kFollow,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual crit-window caster",party,200,220,6900);
    const auto reserve = scenario::make_pet(1,"actual crit-window replacement",party,200,220,6900);
    const auto foe = scenario::make_pet(2,"actual outgoing stage donor",{kBoost,kBasic,kBasic,kBasic,kBasic},150,180,7900);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* active(const BattleContext& ctx,int start) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& data = *node.getEffect();
        const auto cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect.logic;
        CHECK(!found && node.owner() == kOwner && node.source_id_ == kEffect && node.getTriggerState() == kTiming &&
                  node.getRegisteredRound() == start && node.getDurationRounds() == 2 && !node.once_ &&
                  node.scope_ == EffectScope::ON_STAGE && data.logic == cast && EffectFactory::is_clone_audited(data) &&
                  data.args.owned_int_args == std::vector({kOwner,kFoe}) &&
                  data.args.owned_vec_offsets == std::vector({0}) && data.args.owned_vec_sizes == std::vector({2}),
              "actual crit node retains original owned payload, next-round registration, audit identity and stage epoch");
        found = &node;
    }
    return found;
}

void prepare(Source& game,bool boost) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,4,{0,100,2});
    CHECK(move.id == kBoost && move.must_hit && move.maxPP == 15,"real Attack donor uses the complete genuine boost skill");
    const auto rng = cursor(ctx);
    const int round = ctx.roundCount, pp = move.pp;
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,boost ? Action::SelectSkill : Action::Skip,0);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && cursor(ctx) == rng && pp-move.pp == int(boost) &&
              ctx.ability_levels[kFoe][kAttack] == (boost ? 2 : 0),"genuine original boost and empty control advance legal choice without RNG");
}

int drain(Source& game,int slot,bool donated,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    check_native(move,kEffect,{2});
    CHECK(move.id == (slot == 0 ? kPhysical : kSpecial) && move.type == (slot == 0 ? SkillType::Physical : SkillType::Special) &&
              move.maxPP == 20 && move.priority == (slot == 0 ? 3 : 2) && move.accuracy == (slot == 0 ? 100 : 97) &&
              !move.must_hit && move.power == 85 && move.critical_strike_rate == 0 && move.carryEffects.empty(),
          "both authentic priority transfer carriers use the full real move and original accuracy");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    CHECK((witness.next()%100 >= move.accuracy) == miss,"native accuracy decides whether to attempt real transfer");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    const bool moved = donated && !miss;
    CHECK(ctx.roundCount == round+1 && hp-pet(ctx,kFoe).hp() == red && (red > 0) == !miss && pp-move.pp == 1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && !ctx.crit_happened[kOwner] &&
              ctx.ability_levels[kOwner][kAttack] == (moved ? 2 : 0) && ctx.ability_levels[kFoe][kAttack] == (donated && !moved ? 2 : 0) &&
              bool(active(ctx,round+1)) == moved,"actual source moves the true donor stage and opens only the succeeding real critical window");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.amount > 0 && e.stat_loss_kind == 1;
    }),int(moved),"real absorb, no positive stage and natural miss have distinct native ledger paths");
    return red;
}

int strike(auto& game,bool crit) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    CHECK(move.id == kFollow && move.must_hit && move.critical_strike_rate == 0 && move.type == SkillType::Special &&
              move.maxPP == 5 && move.effectBranches().empty(),"genuine special follow-up has no natural crit roll, movesets or physical-stage dependency");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next();
    submit(game,kOwner,Action::SelectSkill,2);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(ctx.crit_happened[kOwner] == crit && ctx.ws.must_crit[kOwner] == crit && red > 0,
          "1180 copied next-round node produces the actual original critical hit");
    CHECK(ctx.roundCount == round+1 && red == ctx.ws.raw_attack_damage[kOwner] && pp-move.pp == 1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual forced critical or ordinary red does not introduce an RNG draw");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"the original real critical or normal hit pays its actual HP debit");
    std::cout << "1180: round=" << round << " crit=" << crit << " red=" << red << std::endl;
    return red;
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), empty(fixture(),1234u), special(fixture(),1234u), missed(fixture(),14u);
    for (auto* g : {&mother,&direct,&special,&missed}) prepare(*g,true);
    prepare(empty,false);
    const int initial = drain(mother,0,true), reference = drain(direct,0,true);
    drain(empty,0,false);
    drain(special,1,true);
    drain(missed,1,true,true);
    CHECK(initial == reference && initial > 0 && cursor(mother.context()) == cursor(empty.context()),
          "both real same-seed drain and no-op control use the same natural hit and variance draws");
    const auto& root = mother.context();
    constexpr int start = 2;
    const Exact parked(root);
    parked.matches(direct.context(),"authentic same-seed donor transfer and new future window match exactly");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(active(replay,start) && replay.ability_levels[kOwner][kAttack] == 2,"cloned real next-round critical node is separate from the preserved transferred Attack stage");
    parked.matches(replay,"actual critical window and original stage transfer survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !active(other,start) && other.ability_levels[kOwner][kAttack] == 0 &&
              cursor(other) == cursor(root),"true replacement invalidates original stage-bound critical node and stages without changing RNG");
    strike(*sibling,false);
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const int actual = strike(*fork,i<2);
        const int baseline = strike(empty,false);
        CHECK(cursor(replay) == cursor(empty.context()) && (i<2 ? actual > baseline : actual == baseline),
              "same true special variance distinguishes two critical hits from an ordinary hit at expiry; stolen physical Attack is not the cause");
        before.matches(direct.context(),"real automatic critical cannot advance independent play");
        const int expected = strike(direct,i<2);
        CHECK_EQ(actual,expected,"independent real damage matches after actual true critical state copying");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, buckets, RNG and full tape match");
        parked.matches(root,"copy of true critical window cannot advance original game");
        alternate.matches(other,"the real different replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
