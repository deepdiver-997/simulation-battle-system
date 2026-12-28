// Native 25115 gates on actual execution sequence, not a selection or landed damage.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1053, kKey = 990167300, kMax = 7200;
constexpr int kFull = 25115, kWound = 28849, kMiss = 30965, kBasic = 10037, kAttr = 20012;
constexpr int kIce = int(AbnormalStatusId::Icebound);
constexpr State kTiming = State::BATTLE_ROUND_END;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual sequence-watching caster",{kFull,kBasic,kBasic,kBasic,kBasic},210,220,kMax);
    const auto bar = std::array{kWound,kMiss,kBasic,kAttr,kBasic};
    const auto foe = scenario::make_pet(2,"actual attack and attribute execution source",bar,160,180,12000);
    const auto fresh = scenario::make_pet(2,"real clean alternative target",bar,160,180,12000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,fresh,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* live(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,item] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (item.source_id_ != kEffect || item.isExpired(ctx.roundCount) || item.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *item.getEffect();
        const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT);
        CHECK_EQ(item.getRegisteredRound(),2,"original nominal registration is next round despite opener already paying native recovery");
        CHECK(!found && item.getDurationRounds() == 3 && item.owner() == kOwner &&
                  item.scope_ == EffectScope::ON_STAGE && !item.once_ && item.getTriggerState() == kTiming &&
                  e.id == kEffect && e.logic == cast[1].effect.logic && EffectFactory::is_clone_audited(e) &&
                  e.args.owned_int_args == std::vector({kOwner,kFoe,kIce,3}) && e.args.owned_vec_offsets == std::vector({0}) &&
                  e.args.owned_vec_sizes == std::vector({4}),"actual original round-end bridge retains full metadata and owned tagged four integers");
        found = &item;
    }
    return found;
}

void setup(Source& game) {
    const auto& ctx = game.context();
    const auto& wound = pet(ctx,kFoe).skills[0];
    check_native(wound,28,{2});
    CHECK(wound.id == kWound && wound.must_hit && wound.maxPP == 2,"genuine original attack source of prior wound keeps native metadata");
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(wound.pp == 1 && pet(ctx,kOwner).hp() == kMax/2 && ctx.skill_use_seq[kFoe] == 1 && cursor(ctx) == rng,
          "real previous opponent action creates nonzero use sequence and genuinely lowers HP");
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto ids = std::array{191,kEffect,843};
    const auto args = std::array{std::vector{kOwner,kFoe,4},std::vector{kOwner,kFoe,3,kIce,3},std::vector{kOwner,kFoe,2,2}};
    CHECK(move.id == kFull && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100 && move.priority == 0 && move.maxPP == 5 &&
              hit.size() == ids.size(),"whole 25115 retains original genuine support flags and complete native branch");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
               EffectFactory::is_clone_audited(hit[i].effect),"exact original ordered co-carriers and owned native payloads retained");
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == 4 && ctx.roundCount == 2 && pet(ctx,kOwner).hp() == kMax/2+kMax/3 && ctx.skill_use_seq[kFoe] == 1 &&
              battle_int_slot(ctx,kKey) == 1 && live(ctx) && cursor(ctx) == rng &&
              ctx.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT),
          "actual native skipped opponent produces real recovery and keeps typed earlier genuine execution baseline and co-carrier ward");
}

struct Result { int red,heal,seq; bool operator==(const Result&) const = default; };

Result turn(auto& game,int slot,bool blocked=false,bool swap=false,bool attr=false,bool expired=false) {
    const auto& ctx = game.context();
    const auto& old = pet(ctx,kFoe);
    const auto& move = old.skills[slot];
    if (!swap) CHECK(move.id == (slot == 1 ? kMiss : slot == 3 ? kAttr : kBasic),"actual original opponent selection retained");
    const int self = pet(ctx,kOwner).hp(), pp = move.pp, old_seq = ctx.skill_use_seq[kFoe], round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    if (slot == 1 && !swap) CHECK(rng.next()%100 == 98 && move.accuracy == 95 && !move.must_hit,"genuine 95 attack misses naturally, but executes and spends one PP");
    if (slot == 2 && !blocked) rng.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::SelectSkill,slot);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kFoe], heal = pet(ctx,kOwner).hp()-self+red;
    const int executed = int(!blocked && !swap);
    CHECK((red > 0) == (slot == 2 && !blocked) && pp-move.pp == executed && ctx.skill_use_seq[kFoe] == old_seq+executed &&
              ctx.roundCount == round+1 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "real miss, real disabled selection, attribute and genuine switch distinguish actual executions and exact dice");
    const bool status = slot == 1 && !swap;
    if (status) CHECK(ctx.get_abnormal_status_end_round(kFoe,kIce) == round+2 && ctx.has_active_abnormal_status(kFoe,kIce),
                     "1053 copied exact typed execution baseline admits original true miss as a real attack and applies Icebound");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kIce;
    }),int(status),"real current control is only emitted for an actual eligible attack execution");
    CHECK_EQ(heal,(!status && !expired ? kMax-self : 0),"1053 actually heals the prior eligible wound, not a genuine executed attack");
    CHECK_EQ(battle_int_slot(ctx,kKey).value_or(-1),old_seq+int(executed && !expired),"real copied typed check sequence updates only while window is active");
    if (swap) CHECK(ctx.on_stage[kFoe] == slot,"actual different target enters, but selecting that replacement is not an attack or a use");
    if (attr) CHECK(ctx.is_immune(kFoe,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT),"true native attribute executed its own original ward without being treated as an attack");
    return {red,heal,ctx.skill_use_seq[kFoe]};
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round,label << ": exact raw timers match");
    }
};

void test() {
    Source mother(fixture(),14u), direct(fixture(),14u);
    setup(mother);
    setup(direct);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent genuine nonzero attack sequence and prior native wound match exactly");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(live(replay) && battle_int_slot(replay,kKey) == 1,"actual original typed baseline and native bridge survive valid clone");
    parked.matches(replay,"admitted copied actual sequence and native co-carrier state are exact");
    auto sibling = mother.clone();
    auto attribute = mother.clone();
    CHECK(turn(*sibling,1,false,true).heal == 1200 && turn(*attribute,3,false,false,true).heal == 1200,
          "genuine different switch or Attribute advances recovery, not original attack control");
    const Exact alternate(sibling->context()), attr_state(attribute->context());
    const auto slots = std::array{1,2,3,2};
    for (int i=0; i<4; ++i) {
        const Exact before(direct.context());
        const auto actual = turn(*fork,slots[i],i==1,false,i==2,i==3);
        before.matches(direct.context(),"actual cloned executed miss or blocked attack cannot advance independent native replay");
        CHECK(actual == turn(direct,slots[i],i==1,false,i==2,i==3),"same original genuine miss, skipped action and expiry reproduce outcomes");
        Exact(direct.context()).matches(replay,"actual HP, stages, PP, typed int, raw timers, bucket and complete tape match");
        parked.matches(root,"actual cloned next attacks cannot change the original genuine typed sequence");
        alternate.matches(sibling->context(),"real target switch remains isolated");
        attr_state.matches(attribute->context(),"real status action remains independently isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
