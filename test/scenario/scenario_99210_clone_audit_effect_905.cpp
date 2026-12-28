// Real 38569 [945,905]. Genuine round breaking restores the caster through
// 945; a separate real boost clear grants the opponent's 905 healing block.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 905;
constexpr int kMove = 38569, kWindow = 25587, kBoost = 20065, kHeal = 20309, kBasic = 10037;
constexpr int kOwnerHp = 5500, kFoeHp = 6000;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1,"audit owner",{kMove,kBasic,kBasic,kBasic,kBasic},200,150,kOwnerHp);
    const auto foe = scenario::make_pet(2,"audit target",{kBasic,kWindow,kBoost,kHeal,kBasic},100,160,kFoeHp);
    const auto reserve = scenario::make_pet(3,"audit reserve",{kBasic,kWindow,kBoost,kHeal,kBasic},100,160,kFoeHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}), SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual input completes one round");
}

const RuleTicket* rule(const BattleContext& ctx) {
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id == kEffect && !ctx.rule_center_.is_expired(ticket,ctx.roundCount)) return &ticket;
    }
    return nullptr;
}

void check_rule(const BattleContext& ctx, int round) {
    const auto* t = rule(ctx);
    CHECK(t && t->source_owner == kFoe && t->target == kFoe && t->scope == EffectScope::ON_STAGE && t->source_slot == -1 &&
              t->register_round == round && t->remaining_rounds == 3 && t->remaining_counts == 0 && t->category == RuleCategory::IMMUNE &&
              t->subtype == int(ImmunityType::HEAL_BLOCK) && !t->condition,
          "actual comprehensive three-round heal block keeps exact original provenance and expiry metadata");
}

int prepare(Source& game, bool boost) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK((move.id == kMove && move.type == SkillType::Physical && move.power == 160 && move.accuracy == 95 && move.must_hit &&
           move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty() && hit.size() == 2 &&
           hit[0].effect.id == 945 && hit[1].effect.id == kEffect && hit[1].effect.args.owned_int_args == std::vector{kOwner,kFoe,3}),
          "the complete real 38569 keeps both native clauses and original stats");
    turn(game,Action::Skip,0,Action::SelectSkill);
    const int missing = kOwnerHp - pet(ctx,kOwner).hp();
    CHECK(missing > 0,"actual enemy red creates missing HP for the original coeffect");
    const auto& window = pet(ctx,kFoe).skills[1];
    CHECK(window.id == kWindow && window.effectBranches().at(SkillExecResult::HIT).size() == 3,"the complete opponent window is not synthetic");
    turn(game,Action::Skip,0,Action::SelectSkill,1);
    const auto& stat = pet(ctx,kFoe).skills[2];
    check_native(stat,4,{5,100,1});
    turn(game,Action::Skip,0,boost ? Action::SelectSkill : Action::Skip,2);
    CHECK(stat.id == kBoost && ctx.ability_levels[kFoe][5] == int(boost) && !rule(ctx),"optional real prior boost, no heal-block ticket yet");
    const int round = ctx.roundCount, pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,0,Action::Skip);
    CHECK(move.pp == pp - 1 && pet(ctx,kFoe).hp() < kFoeHp && pet(ctx,kOwner).hp() == kOwnerHp &&
              ctx.ws.last_heal_amount[kOwner] == missing && ctx.ability_levels[kFoe][5] == 0,
          "actual red and original 945 full restoration occur independently of boost clearing");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    }),1,"the independent complete 945 coeffect truly broke the opponent's original round window");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.amount == 1;
    }),int(boost),"genuine boost clear alone enables the 905 ward");
    if (boost) check_rule(ctx,round);
    else CHECK(!rule(ctx),"with genuine break but no boost to clear there is no healing block");
    return round;
}

void heal(auto& game, bool blocked) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[3];
    check_native(move,43,{3});
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    CHECK(hp < kFoeHp && move.id == kHeal,"the genuine heal is used against actual missing HP");
    turn(game,Action::Skip,0,Action::SelectSkill,3);
    const int healed = kFoeHp - hp;
    CHECK_EQ(pet(ctx,kFoe).hp(),blocked ? hp : kFoeHp,"905 cloned heal-block suppresses actual recovery on genuine 20309");
    CHECK(move.pp == pp - 1 && ctx.rng().draw_count() == draws && ctx.ws.last_heal_amount[kFoe] == (blocked ? 0 : healed),
          "the actual attempt spends PP regardless, and ledger/RNG retain original outcomes");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kFoe && e.amount == healed;
    }),int(!blocked),"genuine restoration event appears only for the actual unblocked heal");
    std::cout << "905: round=" << ctx.roundCount - 1 << " blocked=" << blocked << " actual heal=" << ctx.ws.last_heal_amount[kFoe] << std::endl;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::uint64_t draws;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),draws(ctx.rng().draw_count()) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && draws == ctx.rng().draw_count(),label << ": raw abnormal timers and draw count");
    }
};

void test() {
    Source mother(fixture(),1234u),direct(fixture(),1234u),plain(fixture(),1234u);
    const int start = prepare(mother,true), witnessed = prepare(direct,true);
    CHECK_EQ(start,witnessed,"actual independent cast round agrees");
    prepare(plain,false);
    heal(plain,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"both independent real casts reach the same nondefault legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_rule(replay,start);
    parked.matches(replay,"original copied block and genuine damage are present at admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::SelectSkill,1,Action::ChoosePet,1);
    CHECK(other.on_stage[kFoe] == 1 && !rule(other) && pet(other,kFoe).hp() < kFoeHp,
          "a real target switch discards the ON_STAGE ward and a real attack wounds the new target");
    heal(*sibling,false);
    const Exact switched(other);
    parked.matches(root,"real swap cannot change source");
    parked.matches(replay,"real swap cannot clear replay's ward");
    for (bool blocked : {true,true,false}) {
        const Exact before(direct.context());
        heal(*fork,blocked);
        before.matches(direct.context(),"replay heal attempt cannot advance independent play");
        heal(direct,blocked);
        Exact(direct.context()).matches(replay,"identical real HP, PP, stages, timers, buckets, RNG and tape through expiry");
        parked.matches(root,"paired play cannot modify parked source");
        switched.matches(other,"paired play cannot modify the actual alternate target");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
