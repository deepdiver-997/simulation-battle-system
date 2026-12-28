// Real 19291 [582:2,672] decides its mutually exclusive clauses after
// actual red damage; a genuine defeat decision retains the full heal.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 19291, kBasic = 10037, kMax = 6400;
constexpr unsigned kSeed = 1234u, kMissSeed = 2234u;

std::array<SeerRobot,2> fixture(bool lethal) {
    const auto owner = scenario::make_pet(1,"defeat healer",{kMove,kBasic,kBasic,kBasic,kBasic},200,400,kMax);
    const std::array<int,5> attacks{kBasic,kBasic,kBasic,kBasic,kBasic};
    const auto lead = scenario::make_pet(2,"defeat heal lead",attacks,140,540,lethal ? 170 : 6600);
    const auto left = scenario::make_pet(3,"defeat heal left reserve",attacks,140,200,4800);
    const auto right = scenario::make_pet(4,"defeat heal right reserve",attacks,140,310,6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({lead,left,right,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void carriers(const Skills& move) {
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 150 && !move.must_hit && move.accuracy == 95 &&
              move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty() &&
              hit.size() == 2,"complete original special 19291 preserves natural hit, finite PP and both clauses");
    CHECK((hit[0].effect.id == 582 && hit[1].effect.id == 672 &&
           hit[0].effect.args.owned_int_args == std::vector{kOwner,kFoe,2} &&
           hit[1].effect.args.owned_int_args == std::vector{kOwner,kFoe}),"both original clauses are present in their DB order");
    for (const auto& branch : hit) {
        const auto& e = branch.effect;
        CHECK(EffectFactory::is_clone_audited(e) && !e.args.extra && !Skills::is_parsed_unit_effect(e),
              "both original clauses are fully loaded audited native nodes");
    }
}

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
}

void forced(const BattleContext& ctx) {
    CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.current_player_id_ == kFoe &&
              ctx.on_stage[kFoe] == 0 && pet(ctx,kFoe).hp() == 0 && ctx.is_death_registered(kFoe,0) &&
              ctx.last_damage_actor[kFoe][0] == kOwner,
          "real red defeat pauses at the true attributed replacement choice");
}

void bridges(const BattleContext& ctx,int round,bool actual_hit,bool nonlethal) {
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[1].effect;
    int bridge_count = 0, followup_count = 0;
    for (const auto& [timing,sides] : ctx.skills_effects.all()) {
        for (const auto& [key,node] : sides[kOwner]) {
            if (node.source_id_ == 582 && timing == State::BATTLE_ROUND_START) ++followup_count;
            if (node.source_id_ != 672) continue;
            ++bridge_count;
            const auto& e = *node.getEffect();
            CHECK((timing == State::BATTLE_FIRST_AFTER_ACTION || timing == State::BATTLE_SECOND_AFTER_ACTION) &&
                      node.getTriggerState() == timing && node.owner() == kOwner && node.getRegisteredRound() == round &&
                      node.valid_id_ == ctx.round_effect_valid_id[kOwner] && node.scope_ == EffectScope::ON_STAGE &&
                      node.getDurationRounds() == 1 && !node.once_,"original two after-action buckets retain one-round metadata");
            CHECK((e.id == 672 && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
                   e.args.owned_int_args == std::vector{kOwner,kFoe} && e.args.owned_vec_offsets == std::vector{0} &&
                   e.args.owned_vec_sizes == std::vector{2}),"both original two-int bridge payloads are self-owned and cloneable");
        }
    }
    CHECK_EQ(bridge_count,actual_hit ? 2 : 0,"complete real use retains both physical bridges only if it hit");
    CHECK_EQ(followup_count,int(nonlethal),"original 582 next-round guaranteed crit is exclusive to nonlethal hit");
}

int opening(Source& game,bool lethal,bool lands=true) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kOwner).skills[0];
    carriers(skill);
    turn(game,Action::Skip,0,Action::SelectSkill);
    fresh_decision(ctx);
    const int missing = kMax-pet(ctx,kOwner).hp();
    CHECK(missing > 0 && missing < kMax,"true ordinary red opened a real and survivable wound");
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount, pp = skill.pp;
    SbsRng witness(ctx.rng());
    const int roll = witness.next()%100;
    CHECK((roll < skill.accuracy) == lands,"original natural accuracy decides the true hit or miss");
    if (lands) (void)witness.next();
    turn(game,Action::SelectSkill,0,Action::Skip);
    if (lethal) forced(ctx); else fresh_decision(ctx);
    CHECK(skill.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "the genuine carrier paid finite PP and used only its natural hit and variance draws");
    const int heal = lethal ? missing : 0;
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner],heal,"only a genuine red defeat restores the full actual missing HP");
    CHECK_EQ(pet(ctx,kOwner).hp(),kMax-missing+heal,"the real caster's HP records the actual full restoration");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == heal;
    }),int(lethal),"the genuine heal event is emitted exactly once on defeat only");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_OPPONENT_DEFEATED && e.actor == kOwner && e.target == kFoe &&
               e.slot == 0 && e.cause == int(DefeatCause::DAMAGE);
    }),int(lethal),"defeat attribution belongs to the original red hit only");
    bridges(ctx,round,lands,lands && !lethal);
    std::cout << "672: roll=" << roll << " raw=" << ctx.ws.raw_attack_damage[kOwner] << " foe HP=" << pet(ctx,kFoe).hp()
              << " heal=" << heal << " need=" << missing << std::endl;
    return heal;
}

std::unique_ptr<BattleCloneBranch> copy_defeat(Source& game) {
    auto& ctx = game.context();
    std::string error;
    std::lock_guard lock(ctx.run_mutex);
    auto copy = BattleClone::owned_at_decision(ctx,error);
    CHECK(copy,"true defeat replacement decision admits cloning: " << error);
    return copy;
}

void replace(auto& game,int slot) {
    const auto& ctx = game.context();
    forced(ctx);
    const auto rng = cursor(ctx);
    const auto from = ctx.tape_.samples().size();
    submit(game,kFoe,Action::ChoosePet,slot);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == slot && pet(ctx,kOwner).hp() == kMax && cursor(ctx) == rng,
          "the true alternative replacement preserves restored HP and spends no RNG");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kFoe && e.switch_cause == int(SwitchCause::DEATH);
    }),1,"the real chosen defender entered due to defeat, not a synthetic swap");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner;
    }),0,"the original full heal does not replay on entry");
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
    Source mother(fixture(true),kSeed), direct(fixture(true),kSeed), alive(fixture(false),kSeed), miss(fixture(false),kMissSeed);
    const int heal = opening(mother,true);
    CHECK_EQ(opening(direct,true),heal,"independent real defeat leads to the same actual heal");
    opening(alive,false);
    opening(miss,false,false);
    const auto& root = mother.context();
    CHECK(root.ws.raw_attack_damage[kOwner] == alive.context().ws.raw_attack_damage[kOwner] && cursor(root) == cursor(alive.context()),
          "the equal original natural red and RNG only heal when the target really faints");
    const Exact parked(root);
    parked.matches(direct.context(),"actual original defeats reach the same independent selection point");
    auto fork = copy_defeat(mother);
    const auto& replay = fork->context();
    forced(replay);
    CHECK_EQ(pet(replay,kOwner).hp(),kMax,"672 clone retains actual full recovery at the defeat decision");
    CHECK_EQ(replay.ws.last_heal_amount[kOwner],heal,"genuine restoration ledger is copied and separated from red");
    bridges(replay,root.roundCount,true,false);
    parked.matches(replay,"the actual forced-decision refill, bridges, damage ledger, PP, RNG and tape survive");
    auto sibling = copy_defeat(mother);
    const auto& other = sibling->context();
    replace(*sibling,2);
    replace(*fork,1);
    parked.matches(direct.context(),"different true replacements cannot advance independent play");
    replace(direct,1);
    Exact(direct.context()).matches(replay,"same genuine replacement is selected at the actual defeat decision");
    const Exact alternate(other);
    for (bool attack : {false,true}) {
        const auto apply = [attack](auto& game) {
            const auto& ctx = game.context();
            const int hp = pet(ctx,kOwner).hp();
            turn(game,attack ? Action::SelectSkill : Action::Skip,1,Action::SelectSkill);
            fresh_decision(ctx);
            CHECK(pet(ctx,kOwner).hp() < hp && ctx.ws.last_heal_amount[kOwner] == 0,
                  "only new live damage follows replacement; no old full heal repeats");
        };
        const Exact before(direct.context());
        apply(*fork);
        before.matches(direct.context(),"replay cannot spend the independent restored HP");
        apply(direct);
        Exact(direct.context()).matches(replay,"same later actual red, HP, stages, PP, timers, buckets, RNG and tape");
        parked.matches(root,"source defeat choice is still untouched");
        alternate.matches(other,"different real replacement is untouched");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
