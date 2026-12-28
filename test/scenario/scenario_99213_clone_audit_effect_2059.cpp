// Real 28659 [1187,837,2059] installs two Modern wards. The actual first
// immunity has already drained HP before the remaining charge is cloned.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 28659, kProbe = 40007, kBasic = 10037;
constexpr int kWardCount = 205902, kWatcherFlag = 205901, kGrowth = 8370, kEffect = 2059, kMax = 7800;
constexpr int kParalysis = int(AbnormalStatusId::Paralysis), kBurn = int(AbnormalStatusId::Burn);
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"ward owner",{kMove,kBasic,kBasic,kBasic,kBasic},220,160,kMax);
    const auto reserve = scenario::make_pet(2,"ward owner reserve",{kMove,kBasic,kBasic,kBasic,kBasic},220,160,kMax);
    const auto foe = scenario::make_pet(3,"ward probe",{kBasic,kProbe,kBasic,kBasic,kBasic},100,1200,8500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

std::optional<int> slot(const ElfPet& p,int key) {
    const auto it = p.on_stage_storage.find(key);
    if (it == p.on_stage_storage.end()) return std::nullopt;
    const auto* value = storage_cast<int>(&it->second);
    CHECK(value,"the genuine per-pet state is an int, never an opaque object");
    return *value;
}

void turn(auto& game,Action a,int own_slot,Action b,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,a,own_slot);
    submit(game,kFoe,b,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real action choices complete a full FSM round");
}

const RuleTicket* ward(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id == kEffect && !ctx.rule_center_.is_expired(t,ctx.roundCount)) return &t;
    }
    return nullptr;
}

void check_ward(const BattleContext& ctx,int left) {
    const auto* t = ward(ctx);
    CHECK(t && t->source_owner == kOwner && t->target == kOwner && t->source_slot == -1 && t->scope == EffectScope::ON_STAGE &&
              t->category == RuleCategory::IMMUNE && t->subtype == int(ImmunityType::ANOMALY) && t->tier == int(ImmunityTier::Modern) &&
              t->remaining_rounds == 0 && t->remaining_counts == left && !t->condition,
          "the real Modern charge ticket preserves original owner, subtype, counts and ON_STAGE scope");
}

int watcher(const BattleContext& ctx) {
    const auto& entries = ctx.event_center_.watchers();
    CHECK(entries.size() == 1 && battle_int_slot(ctx,kWatcherFlag) == 1,"one actual TEAM listener and its original once-arming typed flag");
    const auto& [handle,w] = *entries.begin();
    CHECK(w.type == EventType::EVENT_ANOMALY_IMMUNED && w.owner == kOwner && w.register_round == 1 && w.duration_rounds == 0 &&
              w.scope_ == WatcherScope::TEAM && !w.once && w.source_effect_id == 0 && w.clone_copyable,
          "the original per-side permanent listener retains its metadata without a captured battle object");
    return handle;
}

int observed_damage(const BattleContext& ctx,std::size_t from,int side,int kind) {
    int total = 0;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.target != side || (kind >= 0 && e.damage_kind != kind)) return false;
        total += e.amount;
        return true;
    });
    return total;
}

struct Probe { int red,heal,debit; bool operator==(const Probe&) const = default; };

Probe react(auto& game,bool blocked,int remaining,bool swap=false) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kFoe).skills[1];
    check_native(skill,2533,{100,kParalysis,2});
    CHECK(skill.id == kProbe && skill.accuracy == 95 && !skill.must_hit && skill.maxPP == 5,
          "full real 40007 keeps its original natural hit and PP fallback behavior");
    const int old_slot = ctx.on_stage[kOwner];
    const int hp = swap ? ctx.seerRobot[kOwner].elfPets[1].hp() : pet(ctx,kOwner).hp();
    const int foe_hp = pet(ctx,kFoe).hp(), pp = skill.pp;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    turn(game,swap ? Action::ChoosePet : Action::Skip,1,Action::SelectSkill,1);
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_IMMUNED && e.actor == kFoe && e.target == kOwner && e.amount == kParalysis;
    }),int(blocked),"actual Modern ward consumes a genuinely attempted Paralysis");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kFoe && e.target == kOwner && e.amount == kParalysis;
    }),int(!blocked),"the real 2533 attempt applies status when no ward is eligible");
    const int own_red = observed_damage(ctx,from,kOwner,int(DamageKind::NORMAL));
    const int foe_events = observed_damage(ctx,from,kFoe,-1);
    const int debit = foe_hp-pet(ctx,kFoe).hp()-foe_events;
    CHECK(own_red > 0 && ctx.rng().draw_count() == draws+2 && skill.pp == (blocked ? skill.maxPP-1 : pp-1),
          "genuine 95-percent hit and red spend PP; native PP refund still applies only on the blocked anomaly");
    CHECK_EQ(debit,blocked ? 200 : 0,"2059 cloned listener drains exactly 200 on the real immunity with no separate damage event");
    const int healed = pet(ctx,kOwner).hp()-hp+own_red;
    CHECK(healed == (blocked ? 200 : 0) && ctx.ws.last_heal_amount[kOwner] == healed,
          "actual missing HP receives exactly the real drain even on the same round as ordinary red");
    if (remaining > 0) check_ward(ctx,remaining);
    else CHECK(!ward(ctx),"no original ward after its real final charge or swap");
    CHECK(slot(pet(ctx,kOwner),kWardCount) == (remaining < 0 ? std::nullopt : std::optional<int>(remaining)),
          "the actual ON_STAGE count tracks consumed charges, or is absent on a reserve");
    if (swap) {
        CHECK(ctx.on_stage[kOwner] == 1 && old_slot == 0 && ctx.seerRobot[kOwner].elfPets[0].on_stage_storage.empty() &&
                  pet(ctx,kOwner).on_stage_storage.empty(),"the real owner switch clears both original local keys and does not transfer either");
    }
    std::cout << "2059: round=" << ctx.roundCount-1 << " blocked=" << blocked << " red=" << own_red
              << " debit=" << debit << " heal=" << healed << " burn_or_other_foe_events=" << foe_events << std::endl;
    return {own_red,healed,debit};
}

int prepare(Source& game) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kOwner).skills[0];
    const auto& hit = skill.effectBranches().at(SkillExecResult::HIT);
    CHECK((skill.id == kMove && skill.type == SkillType::Attribute && skill.accuracy == 95 && skill.must_hit && skill.priority == 0 &&
           skill.maxPP == 5 && skill.carryEffects.empty() && hit.size() == 3 && hit[0].effect.id == 1187 && hit[1].effect.id == 837 && hit[2].effect.id == kEffect &&
           hit[2].effect.args.owned_int_args == std::vector{kOwner,kFoe,2,200}),"full real 28659 preserves all three native clauses");
    turn(game,Action::Skip,0,Action::SelectSkill);
    const int hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp(), pp = skill.pp;
    const auto from = ctx.tape_.samples().size();
    CHECK(kMax-hp > 500,"real preceding attack leaves headroom for both first drain settlements");
    turn(game,Action::SelectSkill,0,Action::Skip);
    CHECK(skill.pp == pp-1 && pet(ctx,kOwner).hp() == hp+300 && foe_hp-pet(ctx,kFoe).hp() == 300+observed_damage(ctx,from,kFoe,-1) &&
              ctx.has_active_abnormal_status(kFoe,kBurn) && slot(pet(ctx,kOwner),kGrowth) == 100 && slot(pet(ctx,kOwner),kWardCount) == 2,
          "real 1187 applies Burn and real 837 settles a separate 300-point direct drain and +100 growth");
    check_ward(ctx,2);
    const int watch_id = watcher(ctx);
    react(game,true,1);
    CHECK(watcher(ctx) == watch_id && slot(pet(ctx,kOwner),kGrowth) == 100,"actual first 2059 immunity consumes exactly one ward and leaves the coeffect state unchanged");
    return watch_id;
}

struct Exact {
    nlohmann::json state;
    StateTape tape;
    explicit Exact(const BattleContext& ctx) : state(nlohmann::json::parse(ctx.getFullStateJson())),tape(ctx.tape_) {
        state.erase("uuid");
        state["decision"] = {int(ctx.currentState),ctx.roundCount,ctx.operation_collected,ctx.current_player_id_,int(ctx.first_submitted_side),ctx.need_input()};
        state["cursor"] = {ctx.rng().state(),ctx.rng().draw_count()};
        state["timers"] = ctx.abnormal_status_end_round;
        state["battleFlag"] = battle_int_slot(ctx,kWatcherFlag).value_or(-1);
        state["battleKeys"] = ctx.plugin_storage.size();
        for (int side = 0; side < 2; ++side) {
            state["stages"].push_back(ctx.ability_levels[side]);
            for (int i = 0; i < 6; ++i) {
                const auto& p = ctx.seerRobot[side].elfPets[i];
                CHECK(p.soulmark_storage.empty(),"no unrelated soulmark storage");
                state["pets"].push_back({side,i,p.on_stage_storage.size(),slot(p,kWardCount).value_or(-1),slot(p,kGrowth).value_or(-1)});
            }
        }
        for (const auto& [id,w] : ctx.event_center_.watchers()) {
            state["watchers"].push_back({id,int(w.type),w.owner,w.register_round,w.duration_rounds,w.once,int(w.scope_),w.valid_id_,w.source_effect_id,w.clone_copyable});
        }
        for (const auto* bucket : {&ctx.skills_effects,&ctx.soul_mark_effects,&ctx.suit_effects,&ctx.passive_effects,&ctx.updater_effects}) {
            auto rows = nlohmann::json::array();
            for (const auto& [timing,sides] : bucket->all()) {
                for (int side = 0; side < 2; ++side) for (const auto& [key,n] : sides[side]) {
                    rows.push_back({int(timing),side,key,n.getEffectId(),n.owner(),n.source_id_,n.valid_id_,n.once_,int(n.scope_),
                                    n.getRegisteredRound(),n.getDurationRounds(),n.getEffect()->args.owned_int_args});
                }
            }
            std::sort(rows.begin(),rows.end());
            state["buckets"].push_back({bucket->active_round_count(0),bucket->active_round_count(1),std::move(rows)});
        }
        CHECK(!tape.overflowed(),"real event tape is complete");
    }
    void matches(const BattleContext& ctx,const char* text) const {
        const Exact found(ctx);
        CHECK(state == found.state,text << ": " << nlohmann::json::diff(state,found.state).dump());
        CHECK(tape.samples() == found.tape.samples() && tape.next_seq() == found.tape.next_seq(),text << ": exact tape differs");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed);
    const int handle = prepare(mother), straight = prepare(direct);
    CHECK_EQ(handle,straight,"independent actual listeners occupy the same handle");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"the first true immunity and real drain already happened in both games");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ward(replay,1);
    CHECK(watcher(replay) == handle && slot(pet(replay,kOwner),kWardCount) == 1 && slot(pet(replay,kOwner),kGrowth) == 100,
          "the real remaining ward count, watcher and typed coeffect values survived admission");
    parked.matches(replay,"actual staged state already copied before any replay input");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    react(*sibling,false,-1,true);
    CHECK(watcher(other) == handle,"the genuine TEAM listener survives switch, but lacks both local charge and ward");
    const Exact switched(other);
    parked.matches(root,"actual alternative swap leaves source with one ward");
    parked.matches(replay,"actual alternative swap does not consume the replay ward");
    for (bool blocked : {true,false}) {
        const Exact before(direct.context());
        const Probe result = react(*fork,blocked,0);
        before.matches(direct.context(),"replay attempt leaves independent play parked");
        CHECK(result == react(direct,blocked,0),"actual paired outcomes agree through consumption and later true Paralysis");
        Exact(direct.context()).matches(replay,"exact HP, PP, stages, timers, all real typed keys, watchers, buckets, RNG and tape match");
        parked.matches(root,"continuing the replay does not consume the original remaining ward");
        switched.matches(other,"continuing replay does not advance the actual reserve");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
