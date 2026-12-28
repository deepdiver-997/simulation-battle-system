// Real 28099 [4,4,155:2] restores genuinely missing HP, clears a prior
// Attack drop and applies ordinary self-Sleep. Preserve both real boosts.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kRest = 28099, kSingle = 21422, kAncient = 20050, kGrowl = 20002, kBasic = 10037;
constexpr int kSleep = int(AbnormalStatusId::Sleep), kMax = 6500;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const std::array<int,5> moves{kRest,kBasic,kAncient,kSingle,kBasic};
    const auto owner = scenario::make_pet(1,"rest caster",moves,200,220,kMax);
    const auto reserve = scenario::make_pet(2,"rest reserve",moves,200,200,6200);
    const auto foe = scenario::make_pet(3,"rest target",{kBasic,kGrowl,kBasic,kBasic,kBasic},140,1400,7100);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx) { return ctx.abnormal_status_end_round[kOwner][kSleep]; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual submitted actions advance exactly one round");
}

int rest(Source& game,bool immune=false,bool single=false) {
    const auto& ctx = game.context();
    turn(game,Action::Skip,0,Action::SelectSkill);
    const int wounded = pet(ctx,kOwner).hp();
    CHECK(wounded > 0 && wounded < kMax && kMax-wounded == ctx.ws.raw_attack_damage[kFoe],"real opposing attack makes a genuine survivable wound");
    if (immune) {
        check_native(pet(ctx,kOwner).skills[2],48,{5});
        turn(game,Action::SelectSkill,2);
    }
    check_native(pet(ctx,kFoe).skills[1],5,{0,100,-1});
    turn(game,Action::Skip,0,Action::SelectSkill,1);
    CHECK(ctx.ability_levels[kOwner][0] == -1 && pet(ctx,kOwner).hp() == wounded && raw(ctx) == 0,
          "genuine Growl supplies the actual current drop without healing or applying sleep");
    const auto& skill = pet(ctx,kOwner).skills[single ? 3 : 0];
    if (single) {
        check_native(skill,155,{2});
        CHECK(skill.id == kSingle && skill.accuracy == 100 && skill.maxPP == 1,"authentic alternate rest has exactly one total PP");
    } else {
        const auto& hit = skill.effectBranches().at(SkillExecResult::HIT);
        CHECK(skill.id == kRest && skill.accuracy == 95 && skill.maxPP == 10 && hit.size() == 3,
              "whole original high-coverage rest preserves both co-carriers");
        const std::array ids {4,4,155};
        const std::array args {std::vector{kOwner,kFoe,1,100,2},std::vector{kOwner,kFoe,3,100,2},std::vector{kOwner,kFoe,2}};
        for (std::size_t i=0; i<ids.size(); ++i) {
            const auto& e = hit[i].effect;
            CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && !e.args.extra &&
                      EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e),"all original native rest clauses and params are intact");
        }
    }
    CHECK(skill.type == SkillType::Attribute && skill.must_hit && skill.priority == 0 && skill.carryEffects.empty() &&
              ctx.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT,kSleep) == immune,
          "original hit flags and genuine alternate Ancient immunity establish the real self-Sleep outcome");
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    const int pp = skill.pp, round = ctx.roundCount, healed = kMax-wounded;
    turn(game,Action::SelectSkill,single ? 3 : 0);
    CHECK(skill.pp == pp-1 && cursor(ctx) == rng && pet(ctx,kOwner).hp() == kMax && ctx.ws.last_heal_amount[kOwner] == healed &&
              ctx.ability_levels[kOwner][0] == 0 && ctx.ability_levels[kOwner][1] == (single ? 0 : 2) &&
              ctx.ability_levels[kOwner][3] == (single ? 0 : 2) && raw(ctx) == (immune ? 0 : round+2),
          "real rest pays original PP and separates full heal, drop clearing, co-boosts and raw Sleep outcome");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == healed;
    }),1,"actual full restoration exactly matches the recorded prior red wound");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == (immune ? EventType::EVENT_ANOMALY_IMMUNED : EventType::EVENT_ANOMALY_APPLIED) &&
               e.actor == kOwner && e.target == kOwner && e.amount == kSleep;
    }),1,"real self-applied Sleep or genuine immunity is distinct from heal and clear");
    std::cout << "155: skill=" << skill.id << " restored=" << healed << " sleep=" << raw(ctx) << " immune=" << immune
              << " PP=" << skill.pp << std::endl;
    return healed;
}

void attempt(auto& game,bool asleep) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[1];
    const int pp = move.pp, hp = pet(ctx,kFoe).hp();
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,1);
    CHECK_EQ(move.pp,pp-int(!asleep),"155 copied actual self-Sleep prevents the attempted attack and PP use");
    CHECK((pet(ctx,kFoe).hp() == hp) == asleep && ctx.rng().draw_count() == draws+int(!asleep),
          "actual later red and variance are absent only in the real active sleep round");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), warded(fixture(),kSeed), one_pp(fixture(),kSeed);
    const int healed = rest(mother);
    const int straight = rest(direct), protected_heal = rest(warded,true), single_heal = rest(one_pp,false,true);
    CHECK_EQ(straight,healed,"independent original rest heals the same real wound");
    CHECK_EQ(protected_heal,healed,"real Ancient protection changes only self-Sleep, not the original restoration");
    CHECK_EQ(single_heal,healed,"real one-PP rest also restores the actual wound and self-Sleeps");
    attempt(warded,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent true healing, self-Sleep and boosts reach the same actual decision");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1);
    CHECK(other.on_stage[kOwner] == 1 && !other.has_active_abnormal_status(kOwner,kSleep) &&
              other.seerRobot[kOwner].elfPets[0].hp() == kMax,"genuinely chosen reserve neither walks back the heal nor inherits the active Sleep");
    attempt(*sibling,false);
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"actual self-Sleep timer and non-default full recovery and boosts survive admission");
    for (const bool asleep : {true,false}) {
        const Exact before(direct.context());
        attempt(*fork,asleep);
        before.matches(direct.context(),"actual replay cannot advance independent straight play");
        attempt(direct,asleep);
        Exact(direct.context()).matches(replay,"matching authentic attempts preserve HP, PP, raw timers, stages, buckets, RNG and tape");
        parked.matches(root,"clone cannot spend the actual source recovery or Sleep timer");
        alternate.matches(other,"actual copied attempts do not advance the genuine switched lane");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
