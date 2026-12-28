// The complete 25099 keeps both its six-stat boost and next-round priority.
// Two real after-action buckets must preserve the original capped/low-HP heal.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 25099, kBasic = 10037, kWound = 32514, kFast = 16308;
constexpr int kMax = 8000, kFoeMax = 13500, kHeal = kMax/2, kWoundPink = kFoeMax*30/100, kRounds = 4;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kMove,kBasic,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"after-action caster",moves,200,220,kMax);
    const auto reserve = scenario::make_pet(2,"after-action reserve",moves,190,200,kMax);
    const auto foe = scenario::make_pet(3,"after-action target",{kWound,kFast,kBasic,kBasic,kBasic},140,180,kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void inspect(const Skills& move) {
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {585,927,843};
    const std::array args {std::vector{kOwner,kFoe,1,1,1,1,1,1},std::vector{kOwner,kFoe,4,2,2},std::vector{kOwner,kFoe,2,1}};
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100 && move.priority == 0 &&
              move.maxPP == 5 && move.carryEffects.empty() && hit.size() == ids.size(),"original carrier retains all clauses and its actual finite PP");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && !Skills::is_parsed_unit_effect(e),"all original native clauses, order and parameter groups remain intact");
    }
}

void shape(const BattleContext& ctx,int opened) {
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[1].effect;
    for (State timing : {kFirst,kSecond}) {
        int count = 0;
        for (const auto& [key,node] : ctx.skills_effects.at(timing,kOwner)) {
            if (node.source_id_ != 927) continue;
            ++count;
            const auto& e = *node.getEffect();
            CHECK(node.owner() == kOwner && node.getTriggerState() == timing && node.scope_ == EffectScope::ON_STAGE &&
                      !node.once_ && node.valid_id_ == ctx.round_effect_valid_id[kOwner] && node.getRegisteredRound() == opened &&
                      node.getDurationRounds() == kRounds && !node.isExpired(ctx.roundCount),"actual paired window retains its original timing, source, owner, epoch and lifetime");
            CHECK((e.id == 927 && e.logic == cast.logic && e.args.owned_int_args == std::vector{kOwner,kFoe,2,2} &&
                   e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{4} &&
                   EffectFactory::is_clone_audited(e) && !e.args.extra),"original independent paired tick uses owned arguments and native audited function identity");
        }
        CHECK_EQ(count,1,"real opening created exactly one node at each original after-action timing");
    }
}

struct Pay { int heal,pink; };

Pay play(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0,
         bool active=false,State timing=kFirst) {
    const auto& ctx = game.context();
    const auto& original = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : original;
    const auto& rival = pet(ctx,kFoe);
    const auto& out = original.skills[own == Action::SelectSkill ? slot : 0];
    const auto& in = rival.skills[foe_slot];
    const int old_hp = original.hp(), hp = target.hp(), foe_hp = rival.hp(), pp = out.pp, foe_pp = in.pp;
    const int round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const bool foe_attack = foe == Action::SelectSkill;
    if (foe_attack && foe_slot == 0) {
        check_native(in,1082,{300,30});
        CHECK(!in.must_hit && in.accuracy == 95 && in.maxPP == 5 && witness.next()%100 < in.accuracy,
              "the actual original wound carrier lands naturally with its independent 30 percent segment");
    }
    if (foe_attack && foe_slot == 1) CHECK(in.id == kFast && in.must_hit && in.priority == 2 && in.maxPP == 15,"real priority attack can force the second after-action bucket");
    if (foe_attack) witness.next();
    if (own == Action::SelectSkill && slot == 1) witness.next();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    const int red_in = foe_attack ? ctx.ws.raw_attack_damage[kFoe] : 0;
    const int pink_in = foe_attack && foe_slot == 0 ? kWoundPink : 0;
    const int red_out = own == Action::SelectSkill && slot == 1 ? ctx.ws.raw_attack_damage[kOwner] : 0;
    const int before_heal = hp-(timing == kSecond ? red_in+pink_in : 0);
    const int heal = active && own == Action::SelectSkill ? std::min(kMax-before_heal,kHeal) : 0;
    const int pink = before_heal < kMax/2 ? heal : 0;
    if (timing == kFirst) {
        CHECK_EQ(ctx.ws.last_heal_amount[kOwner],heal,"927 copied first after-action node restores the real capped HP amount");
    } else {
        CHECK_EQ(ctx.ws.last_heal_amount[kOwner],heal,"927 copied second after-action node restores the real below-half HP amount");
    }
    CHECK(ctx.roundCount == round+1 && target.hp() == hp-red_in-pink_in+heal && target.hp() > 0 && rival.hp() == foe_hp-red_out-pink &&
              out.pp == pp-int(own == Action::SelectSkill) && in.pp == foe_pp-int(foe_attack) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && (!foe_attack || red_in > 0),
          "real actions retain finite PP, red and separate pink damage, actual recovery and deterministic RNG");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && original.hp() == old_hp,"only the true replacement receives its incoming damage");
    std::vector<EventType> ledger;
    for (std::size_t i=from; i<ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) {
                CHECK(e.amount == heal && sample.state == int(timing),"actual healing is capped and uses the original matching after-action slot");
                ledger.push_back(e.type);
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::PERCENT_VALUE)) {
                CHECK(e.amount == pink && sample.state == int(timing),"actual low-HP equal pink follows the heal in the same original slot");
                ledger.push_back(e.type);
            }
        }
    }
    std::vector<EventType> expected;
    if (heal) expected.push_back(EventType::EVENT_HEAL_RESTORED);
    if (pink) expected.push_back(EventType::EVENT_TAKE_DAMAGE);
    CHECK(ledger == expected,"actual healed and matched pink amounts are separate ordered events, not red");
    std::cout << "927: round=" << round << " slot=" << ctx.on_stage[kOwner] << " timing=" << int(timing)
              << " pre-heal=" << before_heal << " heal=" << heal << " pink=" << pink << std::endl;
    return {heal,pink};
}

int start(Source& game) {
    const auto& ctx = game.context();
    inspect(pet(ctx,kOwner).skills[0]);
    play(game,Action::Skip,0,Action::SelectSkill);
    CHECK(pet(ctx,kOwner).hp() < kMax/2,"complete real incoming move creates an actual below-half wound");
    const int opened = ctx.roundCount;
    const auto p = play(game,Action::SelectSkill,0,Action::Skip,0,true);
    CHECK(p.heal == kHeal && p.pink == p.heal && pet(ctx,kOwner).hp() > kMax/2,
          "real first recovery crosses half while still paying equal pink based on original pre-heal HP");
    for (int stage : ctx.ability_levels[kOwner]) CHECK_EQ(stage,1,"the original six-stage co-carrier was not removed");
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
    const int opened = start(mother), independent = start(direct);
    CHECK_EQ(opened,independent,"independent real pre-heal and window start match");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real recovery, pink, stat boosts and priority reach the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,opened);
    parked.matches(replay,"the genuine paired after-action nodes and prior actual outputs survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    play(*sibling,Action::ChoosePet,1,Action::SelectSkill,0);
    CHECK(pet(other,kOwner).hp() < kMax/2,"actual replacement has room for a heal and could deal pink if the old window leaked");
    play(*sibling,Action::SelectSkill,1);
    const Exact alternate(other);

    struct Turn { Action own; int slot; Action foe; int foe_slot; bool active; State timing; };
    const std::array turns {
        Turn{Action::SelectSkill,1,Action::Skip,0,true,kFirst},
        Turn{Action::Skip,0,Action::SelectSkill,0,true,kFirst},
        Turn{Action::SelectSkill,1,Action::SelectSkill,1,true,kSecond},
        Turn{Action::SelectSkill,1,Action::Skip,0,false,kFirst},
    };
    for (std::size_t i=0; i<turns.size(); ++i) {
        const auto& t = turns[i];
        const Exact before(direct.context());
        const auto actual = play(*fork,t.own,t.slot,t.foe,t.foe_slot,t.active,t.timing);
        if (i == 0) CHECK(actual.heal > 0 && actual.heal < kHeal && actual.pink == 0,"live high-HP first slot caps recovery without pink");
        if (i == 1) CHECK(actual.heal == 0 && pet(replay,kOwner).hp() < kMax/2,"genuine Skip does not heal a new real wound in window");
        if (i == 2) CHECK(actual.heal == kHeal && actual.pink == kHeal,"naturally second action on the original wounded target exercises the other real bucket");
        if (i == 3) CHECK(actual.heal == 0 && pet(replay,kOwner).hp() < kMax,"actual expiry leaves a real wound unrecovered");
        before.matches(direct.context(),"continued clone did not advance independent straight play");
        play(direct,t.own,t.slot,t.foe,t.foe_slot,t.active,t.timing);
        Exact(direct.context()).matches(replay,"real continued HP, PP, stages, raw timers, buckets, RNG and tape agree");
        parked.matches(root,"real continued recovery and pink cannot advance the source");
        alternate.matches(other,"genuine replacement outcome remains separate from paired window execution");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
