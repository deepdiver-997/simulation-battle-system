// Real 32857 [1061,48]. A genuine reversal mirrors both real foe boosts;
// real Mist takes the original clear-only path, not the mirror path.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0,kFoe = 1,kMove = 32857,kAttackUp = 20265,kAimUp = 20065,kMist = 20012;
constexpr int kBasic = 10037,kPoisonMove = 24951,kClear = 11940;
constexpr int kPoison = int(AbnormalStatusId::Poison);
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,160,5500);
    const auto foe = scenario::make_pet(2,"audit target",{kAttackUp,kAimUp,kMist,kPoisonMove,kClear},100,160,6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"authentic actions reach the next legal decision");
}

void levels(const BattleContext& ctx,int own,int foe) {
    for (int side : {kOwner,kFoe}) {
        const int v = side == kOwner ? own : foe;
        const std::array expected{v,0,0,0,0,v};
        CHECK(std::ranges::equal(ctx.ability_levels[side],expected),"only Attack and Accuracy were actually changed");
    }
}

bool ward(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.rule_center_.entries(),[&](const auto& t) {
        return t.source_effect_id == 48 && t.target == kOwner && t.category == RuleCategory::IMMUNE &&
               t.subtype == int(ImmunityType::ANOMALY) && t.tier == int(ImmunityTier::Ancient) &&
               !ctx.rule_center_.is_expired(t,ctx.roundCount);
    });
}

int prepare(Source& game,bool mist) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK((move.id == kMove && move.type == SkillType::Special && move.power == 85 && move.accuracy == 98 && !move.must_hit &&
           move.priority == 3 && move.maxPP == 20 && move.critical_strike_rate == 0.0f && move.carryEffects.empty() && hit.size() == 2 &&
           hit[0].effect.id == 1061 && hit[0].effect.args.owned_int_args == std::vector{kOwner,kFoe} &&
           hit[1].effect.id == 48 && hit[1].effect.args.owned_int_args == std::vector{kOwner,kFoe,3}),
          "full actual 32857 retains both original clauses, +3, finite PP and natural 98% accuracy");
    const auto& skills = pet(ctx,kFoe).skills;
    check_native(skills[0],4,{0,100,1});
    check_native(skills[1],4,{5,100,1});
    check_native(skills[2],47,{5});
    const auto rng = cursor(ctx);
    turn(game,Action::Skip,0,Action::SelectSkill,0);
    turn(game,Action::Skip,0,Action::SelectSkill,1);
    turn(game,Action::Skip,0,mist ? Action::SelectSkill : Action::Skip,2);
    levels(ctx,0,1);
    CHECK(skills[0].id == kAttackUp && skills[1].id == kAimUp && skills[2].id == kMist && cursor(ctx) == rng &&
              ctx.is_immune(kFoe,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT) == mist,
          "real deterministic setup makes two boosts; only the genuine Mist lane has reversal protection");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,0,Action::Skip);
    levels(ctx,mist ? 0 : 1,mist ? 0 : -1);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(red > 0 && move.pp == pp-1 && ctx.rng().draw_count() == draws+2 && ward(ctx),
          "the full real native hit spends PP and actual rolls; the separate Ancient ward is unmodified");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.amount == 2;
    }),int(mist),"the genuine blocked reversal still clears both real boosts, but does not mirror");
    return red;
}

int attack(auto& game) {
    const auto& ctx = game.context();
    const int hp = pet(ctx,kFoe).hp(), pp = pet(ctx,kOwner).skills[1].pp;
    const auto& move = pet(ctx,kOwner).skills[1];
    CHECK(move.id == kBasic && move.must_hit,"unchanged authentic ordinary attack is the physical mirror probe");
    turn(game,Action::SelectSkill,1,Action::Skip);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(red > 0 && move.pp == pp-1 && ctx.ws.raw_attack_damage[kOwner] == red,"actual HP and finite PP reconcile with the authentic raw red");
    return red;
}

void clear(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[4];
    check_native(move,33,{});
    CHECK(move.id == kClear && move.must_hit,"true clear probe spends its regular resource and cannot miss from mirrored Accuracy");
    const int pp = move.pp,hp = pet(ctx,kOwner).hp();
    turn(game,Action::Skip,0,Action::SelectSkill,4);
    CHECK(move.pp == pp-1 && pet(ctx,kOwner).hp() < hp && ctx.ability_levels[kOwner][0] == 0 && ctx.ability_levels[kOwner][5] == 0 &&
              ctx.ability_levels[kFoe][0] == -1 && ctx.ability_levels[kFoe][5] == -1,
          "the original mirror is a genuine ordinary boost that a real enemy clear can remove without resetting its own drops");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG draws");
    }
};

void test() {
    Source mother(fixture(),kSeed),direct(fixture(),kSeed),mist(fixture(),kSeed);
    const int root_red = prepare(mother,false), same_red = prepare(direct,false), cleared_red = prepare(mist,true);
    CHECK(root_red == same_red && root_red == cleared_red && cursor(mother.context()) == cursor(mist.context()),
          "same real red and rolls before examining the mirror or clear-only outcome");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real matches reached the original actual mirrored stages");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    levels(replay,1,-1);
    parked.matches(replay,"both genuine mirror states and the other clause are copied");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto& poison = pet(other,kFoe).skills[3];
    check_native(poison,11,{100});
    const int poison_pp = poison.pp;
    turn(*sibling,Action::Skip,0,Action::SelectSkill,3);
    CHECK(poison.id == kPoisonMove && poison.pp == poison_pp-1 && other.get_abnormal_status_end_round(kOwner,kPoison) == 0 && ward(other),
          "the different genuine Ancient Poison attempt is blocked by the retained authentic 48 coeffect");
    const Exact alternate(other);
    parked.matches(root,"the independent real Poison action does not change source");
    parked.matches(replay,"the independent real Poison action does not advance replay's mirror");
    const int expected = attack(direct), neutral = attack(mist);
    CHECK(expected > neutral && cursor(direct.context()) == cursor(mist.context()),"the real mirrored Attack raises actual same-roll red compared with Mist");
    parked.matches(replay,"the independent actual physical attack cannot advance the replay");
    const int hit = attack(*fork);
    CHECK_EQ(hit,expected,"1061 copied actual mirrored Attack impacts the next genuine physical hit");
    Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, runtime buckets, RNG and tape match");
    clear(*fork);
    clear(direct);
    Exact(direct.context()).matches(replay,"the same original clear removes both genuine copied boosts");
    parked.matches(root,"replay cannot clear the original stage mirror");
    alternate.matches(other,"replay cannot advance the actual different Ancient Poison input");
    std::cout << "1061: actual unwarded mirrored red=" << hit << " real Mist red=" << neutral << std::endl;
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
