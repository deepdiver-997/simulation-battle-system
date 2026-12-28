// Real complete 25563 retains its boosts and priority alongside 1039.
// Original first/second action paths restore a fraction or a real full heal.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 25563, kBasic = 10037, kWound = 32514, kFast = 16308;
constexpr int kMax = 8000, kFoeMax = 11200, kPink = kFoeMax*30/100, kRounds = 4;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kMove,kBasic,kBasic,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"low-full heal caster",moves,200,220,kMax);
    const auto reserve = scenario::make_pet(2,"low-full heal reserve",moves,190,220,kMax);
    const auto foe = scenario::make_pet(3,"low-full heal probe",{kWound,kFast,kBasic,kBasic,kBasic},140,180,kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void inspect(const Skills& move) {
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {585,1039,843};
    const std::array args {std::vector{kOwner,kFoe,1,1,1,1,1,1},std::vector{kOwner,kFoe,4,3,2},std::vector{kOwner,kFoe,2,1}};
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100 && move.priority == 0 &&
              move.maxPP == 5 && move.carryEffects.empty() && hit.size() == ids.size(),"complete original skill includes both original non-healing clauses and finite PP");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && !Skills::is_parsed_unit_effect(e),"all original co-carrier order, timing identity and parameters are preserved");
    }
}

int active(const BattleContext& ctx,State timing) {
    int count = 0;
    for (const auto& [key,n] : ctx.skills_effects.at(timing,kOwner)) {
        if (n.source_id_ == 1039 && n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount)) ++count;
    }
    return count;
}

void shape(const BattleContext& ctx,int start) {
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[1].effect;
    for (State timing : {kFirst,kSecond}) {
        CHECK_EQ(active(ctx,timing),1,"the two genuine live caster-owned action slots are isolated");
        for (const auto& [key,n] : ctx.skills_effects.at(timing,kOwner)) {
            if (n.source_id_ != 1039) continue;
            CHECK(n.getRegisteredRound() == start && n.getDurationRounds() == kRounds && n.getTriggerState() == timing &&
                      n.owner() == kOwner && n.scope_ == EffectScope::ON_STAGE && !n.once_,"actual original bridge retains original duration, owner, epoch and timing");
            const auto& e = *n.getEffect();
            CHECK((e.id == 1039 && e.logic == cast.logic && e.args.owned_int_args == std::vector{kOwner,kFoe,4,3,2} &&
                   e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5} &&
                   EffectFactory::is_clone_audited(e) && !e.args.extra),"genuine paired original windows share owned params and native winner identity");
        }
    }
}

int turn(auto& game,Action own,int slot,Action foe,int foe_slot,bool lasting,State timing=kFirst) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& selected = caster.skills[slot];
    const auto& attacking = pet(ctx,kFoe).skills[foe_slot];
    const int hp = target.hp(), prior = caster.hp(), opp_hp = pet(ctx,kFoe).hp();
    const int own_pp = selected.pp, foe_pp = attacking.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    const bool attack = foe == Action::SelectSkill;
    if (attack && foe_slot == 0) check_native(attacking,1082,{300,30});
    if (attack && foe_slot == 1) CHECK(attacking.id == kFast && attacking.must_hit && attacking.priority == 2,"true priority +2 forces actual second after-action slot even against real co-priority");
    SbsRng witness(ctx.rng());
    if (own == Action::SelectSkill && slot == 1 && timing == kFirst) witness.next();
    if (attack) {
        if (!attacking.must_hit) CHECK(witness.next()%100 < attacking.accuracy,"original real mixed attack lands naturally with finite PP");
        witness.next();
    }
    if (own == Action::SelectSkill && slot == 1 && timing == kSecond) witness.next();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kFoe], pink = attack && foe_slot == 0 ? kPink : 0;
    const int pre_heal = hp-(timing == kSecond ? red+pink : 0);
    const int heal = lasting && own == Action::SelectSkill ? (pre_heal < kMax/2 ? kMax-pre_heal : std::min(kMax/3,kMax-pre_heal)) : 0;
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner],heal,"1039 copied actual second action window restores the real below-half caster to full");
    CHECK(ctx.roundCount == round+1 && target.hp() == hp-red-pink+heal && target.hp() > 0 &&
              opp_hp-pet(ctx,kFoe).hp() == ctx.ws.raw_attack_damage[kOwner] && (red > 0) == attack &&
              selected.pp == own_pp-int(own == Action::SelectSkill) && attacking.pp == foe_pp-int(attack) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual red and pink payments, capped recovery, finite PP and natural draws stay independent");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == prior,"actual caster switch takes damage on new target only");
    int events = 0;
    for (std::size_t i=from; i<ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) {
                CHECK(e.amount == heal && sample.state == int(timing),"real heal ledger has exact amount in actual chosen after-action slot only");
                ++events;
            }
        }
    }
    CHECK_EQ(events,int(heal > 0),"no false heal event when completely full, after switching, skipping, or expiry");
    std::cout << "1039: round=" << round << " pre-heal=" << pre_heal << " received red=" << red << " pink=" << pink
              << " healed=" << heal << " timing=" << int(timing) << std::endl;
    return heal;
}

int start(Source& game) {
    const auto& ctx = game.context();
    inspect(pet(ctx,kOwner).skills[0]);
    turn(game,Action::Skip,0,Action::SelectSkill,0,false);
    CHECK(pet(ctx,kOwner).hp() > kMax/2 && kMax-pet(ctx,kOwner).hp() > kMax/3,
          "real mixed hit creates a substantial actual wound above the strict low gate");
    const int opened = ctx.roundCount;
    CHECK_EQ(turn(game,Action::SelectSkill,0,Action::Skip,0,true),kMax/3,"actual initial above-half cast pays exactly a third before admission");
    for (int stage : ctx.ability_levels[kOwner]) CHECK_EQ(stage,1,"the six original non-heal stat boosts are physically present");
    shape(ctx,opened);
    return opened;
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
    Source mother(fixture(),1234u), direct(fixture(),1234u);
    const int opened = start(mother), ref = start(direct);
    CHECK_EQ(opened,ref,"original full carrier reaches actual same legal recovery decision");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"same actual one-third heal and paired future node reach identical decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,opened);
    parked.matches(replay,"admitted clone retains actual non-default heal, stages and both existing bridges");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1,Action::SelectSkill,0,false);
    CHECK(pet(other,kOwner).hp() < kMax && !active(other,kFirst) && !active(other,kSecond),"genuine replacement loses window and really has room to heal");
    turn(*sibling,Action::SelectSkill,1,Action::Skip,0,false);
    const Exact alternate(other);
    struct Step { Action own; int slot; Action foe; int foe_slot; bool lasting; State timing; };
    const std::array steps {Step{Action::Skip,0,Action::SelectSkill,0,true,kFirst},
                            Step{Action::SelectSkill,1,Action::SelectSkill,1,true,kSecond},
                            Step{Action::SelectSkill,1,Action::SelectSkill,0,true,kSecond},
                            Step{Action::SelectSkill,1,Action::Skip,0,false,kFirst}};
    for (std::size_t i=0; i<steps.size(); ++i) {
        const auto& t = steps[i];
        const Exact before(direct.context());
        const int amount = turn(*fork,t.own,t.slot,t.foe,t.foe_slot,t.lasting,t.timing);
        if (i == 0) CHECK(amount == 0 && pet(replay,kOwner).hp() < kMax/2,"actual Skip cannot heal despite new real below-half wound");
        if (i == 1) CHECK(amount > kMax/2 && pet(replay,kOwner).hp() == kMax,"genuine opponent-first attack drives the copied true second-action full-heal branch");
        if (i == 2) CHECK(amount == kMax/3 && pet(replay,kOwner).hp() < kMax && replay.is_second_mover(kOwner),
                          "actual preceding +2 carries into this input; genuine next wound above half pays only the original fraction");
        if (i == 3) CHECK(amount == 0 && pet(replay,kOwner).hp() < kMax,"actual expiry does not restore the still genuine wound");
        before.matches(direct.context(),"actual copied full recovery cannot advance straight control");
        const int independent = turn(direct,t.own,t.slot,t.foe,t.foe_slot,t.lasting,t.timing);
        CHECK_EQ(amount,independent,"actual same fixture response keeps identical finite recovered amount");
        Exact(direct.context()).matches(replay,"real HP, finite PP, grades, raw timers, buckets, RNG and tape agree");
        parked.matches(root,"real copied full recovery cannot heal the original wound");
        alternate.matches(other,"real different reserve and wound remain branch-isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
