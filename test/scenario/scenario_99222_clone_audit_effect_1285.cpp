// Real 36436 [1285:2] debits finite PP only after a genuine nonlethal hit.
// Track the actual low-PP boundary, both action slots and an independent KO.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0,kFoe = 1,kEffect = 1285,kMove = 36436,kBasic = 10037,kOnePp = 13582;
constexpr unsigned kSeed = 1234u;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION,kSecond = State::BATTLE_SECOND_AFTER_ACTION;
using Pp = std::array<int,5>;

std::array<SeerRobot,2> fixture(bool lethal=false,bool second=false) {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},second ? 100 : 210,150,5500);
    const auto foe = scenario::make_pet(2,"audit target",{kOnePp,kBasic,10033,10140,10304},140,150,lethal ? 60 : 7500);
    const auto reserve = scenario::make_pet(3,"audit reserve",{kOnePp,kBasic,10033,10140,10304},150,150,7100);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
Pp pp(const ElfPet& p) { return {p.skills[0].pp,p.skills[1].pp,p.skills[2].pp,p.skills[3].pp,p.skills[4].pp}; }

void turn(auto& game,Action a,int own_slot,Action b,int foe_slot=0) {
    submit(game,kOwner,a,own_slot);
    submit(game,kFoe,b,foe_slot);
}

void nodes(const BattleContext& ctx,int round) {
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
    for (State timing : {kFirst,kSecond}) {
        const auto& bucket = ctx.skills_effects.at(timing,kOwner);
        const auto it = std::find_if(bucket.begin(),bucket.end(),[](const auto& p) { return p.second.source_id_ == kEffect; });
        CHECK(it != bucket.end(),"both original action-slot bridges remain physically present at the reached decision");
        const auto& n = it->second;
        const auto& e = *n.getEffect();
        CHECK((n.owner() == kOwner && n.getTriggerState() == timing && n.getRegisteredRound() == round && n.getDurationRounds() == 1 &&
               n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.once_ && n.scope_ == EffectScope::ON_STAGE &&
               e.logic == cast.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector{kOwner,kFoe,2} &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
              "actual three-int runtime nodes preserve original order, payload, owner and life span");
    }
}

struct Hit { int red,debit; Pp after; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,bool lethal=false,bool second=false) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kOwner).skills[0];
    check_native(skill,kEffect,{2});
    CHECK(skill.id == kMove && skill.type == SkillType::Special && skill.power == 120 && skill.accuracy == 95 && !skill.must_hit &&
              skill.priority == 0 && skill.maxPP == 10 && skill.critical_strike_rate == 0.0f && skill.carryEffects.empty(),
          "real complete 36436 retains its ordinary 95% hit and finite PP");
    const auto& foe = pet(ctx,kFoe);
    const int hp = foe.hp(),skill_pp = skill.pp,round = ctx.roundCount;
    const Pp previous = pp(foe);
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,0,second ? Action::SelectSkill : Action::Skip,1);
    if (lethal) {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.current_player_id_ == kFoe &&
                  ctx.roundCount == round && foe.hp() == 0 && ctx.last_damage_actor[kFoe][0] == kOwner,
              "real lethal damage reaches the ordinary forced replacement instead of a fabricated pause");
    } else {
        fresh_decision(ctx);
        CHECK(foe.hp() > 0 && ctx.roundCount == round+1,"the target genuinely survives the actual red hit");
    }
    const int red = hp-foe.hp();
    CHECK(red > 0 && skill.pp == skill_pp-1 && ctx.rng().draw_count() == draws+2u+unsigned(second) && ctx.is_second_mover(kOwner) == second,
          "a genuine unforced hit paid PP and naturally landed at the expected mover slot");
    Pp amounts{};
    int total = 0;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type != EventType::EVENT_PP_REDUCED || e.target != kFoe) return false;
        CHECK(e.actor == -1 && e.slot >= 0 && e.slot < 5 && e.state == int(second ? kSecond : kFirst),
              "the original primitive emits each actual debit in the matching real AFTER_ACTION bucket");
        amounts[e.slot] += e.amount;
        total += e.amount;
        return true;
    });
    for (int slot=0;slot<5;++slot) {
        const int start = previous[slot]-int(second && slot==1);
        const int taken = lethal ? 0 : std::min(2,start);
        CHECK(pp(foe)[slot] == start-taken && amounts[slot] == taken,"actual finite slot PP clamps at zero or is retained on genuine defeat");
    }
    nodes(ctx,round);
    std::cout << "1285: second=" << second << " KO=" << lethal << " red=" << red << " drained=" << total << std::endl;
    return {red,total,pp(foe)};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual timers and draw count");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed),second(fixture(false,true),kSeed),ko(fixture(true),kSeed);
    const Hit first = cast(mother);
    CHECK((first == cast(direct) && first.after == Pp{0,18,3,3,3} && first.debit == 9),
          "both original plays realize nine total PP, with the genuine one-PP slot clamped to zero");
    const Hit later_mover = cast(second,false,true);
    CHECK((later_mover.after == Pp{0,17,3,3,3} && later_mover.debit == 9),"actual opposing attack spends its own additional PP before the genuine second bridge");
    const Hit lethal = cast(ko,true,false);
    CHECK((lethal.debit == 0 && lethal.after == Pp{1,20,5,5,5}),"authentic KO leaves all original target slots undebited");
    submit(ko,kFoe,Action::ChoosePet,1);
    fresh_decision(ko.context());
    CHECK((pp(pet(ko.context(),kFoe)) == Pp{1,20,5,5,5}),"real forced replacement does not inherit any debit");

    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original native PP outcomes agree before cloning");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).skills[0].pp,0,"1285 clone preserves the actually zeroed finite one-PP slot");
    nodes(replay,0);
    parked.matches(replay,"all real PP and original physical actions were copied");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::SelectSkill,1,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK((other.on_stage[kFoe] == 1 && pp(pet(other,kFoe)) == Pp{1,20,5,5,5} &&
           pp(other.seerRobot[kFoe].elfPets[0]) == first.after && pet(other,kFoe).hp() < 7100),
          "the genuinely different ordinary attack damages a true reserve without altering either PP history");
    const Exact switched(other);
    parked.matches(root,"actual switch and ordinary attack cannot advance source");
    parked.matches(replay,"actual switch and ordinary attack cannot advance replay");
    for (const auto& expected : {Pp{0,16,1,1,1},Pp{0,14,0,0,0}}) {
        const Exact before(direct.context());
        const Hit actual = cast(*fork);
        before.matches(direct.context(),"actual replay actions leave independent straight play parked");
        CHECK(actual == cast(direct) && actual.after == expected,"actual repeated native actions match and clamp more real finite slots to zero");
        Exact(direct.context()).matches(replay,"paired HP, PP, ability levels, raw timers, original buckets, RNG and tape");
        parked.matches(root,"paired native skill does not advance root");
        switched.matches(other,"paired native skill does not advance the genuine alternate reserve");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
