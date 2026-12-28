// Native winning 840 on real 32425 [1164,696,840]. Fork the real KO
// replacement decision with the already-set arm and original TEAM listener.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0,kFoe = 1,kEffect = 840,kMove = 32425,kBoost = 20065,kBasic = 10037;
constexpr int kArm = 990184010,kWatch = 990184020,kCritUses = 94069600,kCritArmed = 94069650;
constexpr int kMax = 7200;
constexpr std::array kReserves{0,4500,6000};
constexpr State kTiming = State::BATTLE_OPPONENT_DEFEAT_STATUS;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(bool lethal=true) {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},240,160,kMax);
    const auto foe = scenario::make_pet(2,"audit lead",{kBasic,kBoost,kBasic,kBasic,kBasic},120,4400,lethal ? 100 : 3000);
    const auto first = scenario::make_pet(3,"first replacement",{kBasic,kBoost,kBasic,kBasic,kBasic},120,160,kReserves[1]);
    const auto second = scenario::make_pet(4,"second replacement",{kBasic,kBoost,kBasic,kBasic,kBasic},120,160,kReserves[2]);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}), SeerRobot({foe,first,second,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
}

const ContinuousEffect* node(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(kTiming,kOwner);
    const auto it = std::find_if(bucket.begin(),bucket.end(),[](const auto& p) { return p.second.source_id_ == kEffect; });
    return it == bucket.end() ? nullptr : &it->second;
}

int watcher(const BattleContext& ctx) {
    const auto& rows = ctx.event_center_.watchers();
    CHECK(rows.size() == 1 && battle_int_slot(ctx,kWatch) == 1,"one genuine 840 listener is armed by the real carrier");
    const auto& [id,w] = *rows.begin();
    CHECK(w.type == EventType::EVENT_ENTER_STAGE && w.owner == kOwner && w.register_round == 2 && w.duration_rounds == 0 &&
              w.scope_ == WatcherScope::TEAM && !w.once && w.source_effect_id == 0 && w.clone_copyable,
          "genuine permanent TEAM listener keeps its original source, owner and registration metadata");
    return id;
}

void decision(const BattleContext& ctx) {
    CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.current_player_id_ == kFoe &&
              ctx.on_stage[kFoe] == 0 && ctx.roundCount == 2 && pet(ctx,kFoe).hp() == 0 && ctx.is_death_registered(kFoe,0),
          "actual FSM pauses at its real attributed defeat replacement decision");
    CHECK(ctx.last_damage_actor[kFoe][0] == kOwner && battle_int_slot(ctx,kArm) == 1,
          "the real native defeat probe set the one-use entry flag after a genuine KO");
    const auto* n = node(ctx);
    CHECK(n && n->getRegisteredRound() == 2 && n->getDurationRounds() == 1 && n->owner() == kOwner && n->source_id_ == kEffect &&
              n->getTriggerState() == kTiming && n->scope_ == EffectScope::ON_STAGE && n->valid_id_ == ctx.round_effect_valid_id[kOwner],
          "the original runtime defeat probe still physically exists at the decision");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[2].effect;
    CHECK((e.logic == cast.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector{kOwner,kFoe} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{2}),
          "the owned original two-int payload preserves exact audited defeat probe identity");
}

int prepare(Source& game,bool lethal) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK((move.id == kMove && move.type == SkillType::Physical && move.power == 160 && move.accuracy == 95 && move.must_hit &&
           move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty() && move.critical_strike_rate == 0.0f && hit.size() == 3 &&
           hit[0].effect.id == 1164 && hit[1].effect.id == 696 && hit[2].effect.id == kEffect &&
           hit[1].effect.args.owned_int_args == std::vector{kOwner,kFoe,40,10,100} &&
           hit[2].effect.args.owned_int_args == std::vector{kOwner,kFoe,3}),"the complete real 32425 retains all original clauses and move properties");
    turn(game,Action::Skip,0,Action::SelectSkill);
    fresh_decision(ctx);
    const int owner_hp = pet(ctx,kOwner).hp();
    CHECK(kMax-owner_hp > kReserves[2]/3 && owner_hp > 0,"actual incoming red leaves room for either real entry restoration");
    turn(game,Action::Skip,0,Action::SelectSkill,1);
    fresh_decision(ctx);
    CHECK(ctx.ability_levels[kFoe][5] == 1,"genuine Attribute supplied the actual 1164 reversal gate");
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    const int pp = move.pp;
    turn(game,Action::SelectSkill,0,Action::Skip);
    if (lethal) decision(ctx);
    else {
        fresh_decision(ctx);
        CHECK(pet(ctx,kFoe).hp() > 0 && pet(ctx,kFoe).hp() < 3000 && !battle_int_slot(ctx,kArm),
              "the same actual carrier on a surviving lead has no entry arm");
    }
    CHECK(move.pp == pp-1 && ctx.rng().draw_count() == draws+1 && !ctx.crit_happened[kOwner] &&
              pet(ctx,kOwner).hp() == owner_hp && ctx.ability_levels[kFoe][5] == -1 &&
              battle_int_slot(ctx,kCritUses) == 1 && battle_int_slot(ctx,kCritArmed) == 1,
          "the actual hit retains original must-hit stats, reverses through 1164 and grows 696 without pre-entry healing");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_OPPONENT_DEFEATED && e.actor == kOwner && e.target == kFoe && e.slot == 0 &&
               e.cause == int(DefeatCause::DAMAGE);
    }),int(lethal),"real opponent defeat attribution distinguishes the lethal lane");
    return watcher(ctx);
}

std::unique_ptr<BattleCloneBranch> copy_defeat(Source& game) {
    std::string error;
    auto& ctx = game.context();
    std::lock_guard lock(ctx.run_mutex);
    auto copy = BattleClone::owned_at_decision(ctx,error);
    CHECK(copy,"real defeat replacement decision admits a clone: " << error);
    return copy;
}

void replace(auto& game,int slot,bool forced,bool armed) {
    const auto& ctx = game.context();
    const int hp = pet(ctx,kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    if (forced) submit(game,kFoe,Action::ChoosePet,slot);
    else turn(game,Action::Skip,0,Action::ChoosePet,slot);
    fresh_decision(ctx);
    const int drain = armed ? kReserves[slot]/3 : 0;
    CHECK(ctx.on_stage[kFoe] == slot && cursor(ctx) == rng,"the genuinely chosen next real pet enters without RNG work");
    CHECK_EQ(pet(ctx,kFoe).hp(),kReserves[slot]-drain,"840 clone listener debits the actual chosen replacement by one third of its own max HP");
    CHECK_EQ(pet(ctx,kOwner).hp(),hp+drain,"the actual in-stage owner receives the equal genuine restoration");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kFoe && e.switch_cause == int(forced ? SwitchCause::DEATH : SwitchCause::ACTIVE);
    }),1,"actual cause of the replacement is preserved");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.amount == drain &&
               e.damage_kind == int(DamageKind::PERCENT_VALUE);
    }),int(armed),"only the successfully armed real entry emits percent damage");
    CHECK(battle_int_slot(ctx,kArm).value_or(0) == 0,"only the first actual entry consumes this defeat grant");
    std::cout << "840: replacement=" << slot << " forced=" << forced << " debit=" << drain << " hp=" << pet(ctx,kFoe).hp() << std::endl;
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round,label << ": actual raw timers differ");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed),direct_alt(fixture(),kSeed),nonlethal(fixture(false),kSeed);
    const int watch = prepare(mother,true), same = prepare(direct,true), alt = prepare(direct_alt,true);
    CHECK(watch == same && watch == alt,"real identical KO lanes have same watcher handles");
    prepare(nonlethal,false);
    replace(nonlethal,1,false,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual KOs reach the same genuine decision");
    auto fork = copy_defeat(mother);
    const auto& replay = fork->context();
    decision(replay);
    CHECK(watcher(replay) == watch,"original watcher materialized at the actual defeat decision");
    parked.matches(replay,"original death, typed arm, probe, RNG and tape are preserved");
    auto sibling = copy_defeat(mother);
    const auto& other = sibling->context();
    replace(*sibling,2,true,true);
    replace(direct_alt,2,true,true);
    Exact(direct_alt.context()).matches(other,"real different replacement follows the direct alternate input branch");
    const Exact different(other);
    parked.matches(root,"real alternate entry does not change the source KO");
    parked.matches(replay,"real alternate entry does not consume replay arm");
    replace(*fork,1,true,true);
    parked.matches(direct.context(),"replay choosing first reserve does not advance independent game");
    replace(direct,1,true,true);
    Exact(direct.context()).matches(replay,"actual independent first reserve reproduces the exact same entry drain");
    replace(*fork,2,false,false);
    replace(direct,2,false,false);
    Exact(direct.context()).matches(replay,"actual later swap does not create a second drain");
    CHECK(watcher(replay) == watch,"original TEAM listener still exists but was not spuriously rearmed");
    parked.matches(root,"later replay did not advance the original KO");
    different.matches(other,"later replay does not affect the actually chosen alternate reserve");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
