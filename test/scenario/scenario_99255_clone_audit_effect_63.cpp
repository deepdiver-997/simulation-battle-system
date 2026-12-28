// Real Growl and Dust create the declines before original 20232 or 10859
// reflects them. Preserve actual propagation, floor/ward and typed verdicts.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMirror = 20232, kRay = 10859, kGrowl = 20002, kDust = 20068, kWard = 27932, kBasic = 10037;
constexpr int kAtk = int(NumericalPropertyIndex::PHYSICAL_ATTACK), kDef = int(NumericalPropertyIndex::DEFENSE), kKey = 63000063;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"mirror caster",{kMirror,kRay,kGrowl,kBasic,kBasic},200,220,6800);
    const auto foe_moves = std::array{kGrowl,kDust,kWard,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"mirror target",foe_moves,140,180,7200);
    const auto reserve = scenario::make_pet(3,"mirror reserve",foe_moves,140,180,7200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int slot=0,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real chosen actions advance exactly one round");
}

int level(const BattleContext& ctx,int side,int stat) { return ctx.ability_levels[side][stat]; }

void drop(auto& game,int who,int stat) {
    const auto& ctx = game.context();
    const int slot = who == kOwner ? 2 : int(stat == kDef);
    const auto& move = pet(ctx,who).skills[slot];
    check_native(move,5,{stat,100,-1});
    CHECK(move.id == (stat == kAtk ? kGrowl : kDust) && !move.must_hit && move.accuracy == 100,"real complete non-guaranteed 100-accuracy drop carrier");
    const int pp = move.pp, to = 1-who, before = level(ctx,to,stat);
    const auto draws = ctx.rng().draw_count();
    turn(game,who == kOwner ? Action::SelectSkill : Action::Skip,slot,who == kFoe ? Action::SelectSkill : Action::Skip,slot);
    CHECK(move.pp == pp-1 && ctx.rng().draw_count() == draws+1 && level(ctx,to,stat) == std::max(-6,before-1),
          "genuine prior decline physically lands and consumes only native accuracy and finite PP");
}

void reflect(auto& game,int slot,std::optional<int> verdict,bool on_cast) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    check_native(move,63,{});
    CHECK(move.id == (slot == 0 ? kMirror : kRay) && move.type == (slot == 0 ? SkillType::Attribute : SkillType::Special) &&
              move.power == (slot == 0 ? 0 : 30) && move.maxPP == (slot == 0 ? 20 : 10) && !move.must_hit && move.accuracy == 100 &&
              move.priority == 0 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),"both complete original native carriers retain their hit flags and finite PP");
    const int pp = move.pp, hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    const auto saved = battle_int_slot(ctx,kKey);
    const std::array own{level(ctx,kOwner,kAtk),level(ctx,kOwner,kDef)};
    const std::array foe{level(ctx,kFoe,kAtk),level(ctx,kFoe,kDef)};
    CHECK((own[0] < 0 || own[1] < 0) == on_cast,"real pre-existing declines distinguish feedback from a no-op use");
    turn(game,Action::SelectSkill,slot);
    const int red = slot == 1 ? ctx.ws.raw_attack_damage[kOwner] : 0;
    CHECK(move.pp == pp-1 && ctx.rng().draw_count() == draws+1+slot && hp-pet(ctx,kFoe).hp() == red && (slot == 0 || red > 0),
          "real attack carrier keeps its ordinary red segment; Attribute does not invent any red");
    CHECK(battle_int_slot(ctx,kKey) == verdict && (on_cast || saved == verdict) && !battle_int_slot(ctx,kKey+1),
          "actual result is a typed owner slot, including preserved history on a no-drop cast");
    std::vector<std::array<int,3>> expected;
    for (int i : {0,1}) {
        const int stat = i == 0 ? kAtk : kDef;
        const bool changes = on_cast && verdict != 3 && own[i] < 0;
        CHECK_EQ(level(ctx,kOwner,stat),changes ? 0 : own[i],"genuine feedback clears only the actual corresponding declines when allowed");
        CHECK_EQ(level(ctx,kFoe,stat),changes ? std::max(-6,foe[i]+own[i]) : foe[i],"genuine feedback lands the same negative level or respects the real floor");
        if (changes) expected.push_back({kOwner,stat,-own[i]});
    }
    for (int i : {0,1}) {
        const int stat = i == 0 ? kAtk : kDef;
        const int delta = level(ctx,kFoe,stat)-foe[i];
        if (delta) expected.push_back({kFoe,stat,delta});
    }
    std::vector<std::array<int,3>> actual;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_STAT_CHANGED) actual.push_back({e.target,e.stat_index,e.level_delta});
        return false;
    });
    CHECK(actual == expected,"real tape distinguishes self clear, actual target decline, floor and immunity");
    std::cout << "63: move=" << move.id << " actual verdict=" << verdict.value_or(0) << " red=" << red
              << " own ATK=" << level(ctx,kOwner,kAtk) << " foe ATK=" << level(ctx,kFoe,kAtk) << std::endl;
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round,label << ": raw timers differ");
    }
};

int attack(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[3];
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::Skip,0,Action::SelectSkill,3);
    const int red = hp-pet(ctx,kOwner).hp();
    CHECK(red > 0 && red == ctx.ws.raw_attack_damage[kFoe] && move.pp == pp-1 && ctx.rng().draw_count() == draws+1,
          "the actually weakened or fresh opponent uses genuine finite-PP red damage");
    return red;
}

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), floor(fixture(),1234u), immune(fixture(),1234u), plain(fixture(),1234u);
    for (auto* game : {&mother,&direct,&immune}) {
        drop(*game,kFoe,kAtk);
        drop(*game,kFoe,kAtk);
        drop(*game,kFoe,kDef);
    }
    reflect(mother,0,1,true);
    reflect(direct,0,1,true);
    for (int i=0; i<6; ++i) drop(floor,kOwner,kAtk);
    drop(floor,kFoe,kAtk);
    reflect(floor,0,2,true);
    drop(immune,kOwner,kAtk);
    check_native(pet(immune.context(),kFoe).skills[2],710,{4});
    turn(immune,Action::Skip,0,Action::SelectSkill,2);
    CHECK(immune.context().is_immune(kFoe,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT),"opponent has the actual live 710 ward");
    reflect(immune,0,3,true);
    reflect(plain,0,std::nullopt,false);

    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"genuine identical transfer and typed success reach the same original decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(battle_int_slot(replay,kKey) == 1,"63 clone retains the real typed successful feedback verdict");
    CHECK(level(replay,kOwner,kAtk) == 0 && level(replay,kOwner,kDef) == 0 && level(replay,kFoe,kAtk) == -2 && level(replay,kFoe,kDef) == -1,
          "copied original gains and actual transferred declines are still distinct");
    parked.matches(replay,"actual reflected levels, typed result, RNG, tape and timing buckets survive clone");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::Skip,0,Action::ChoosePet,1);
    CHECK(other.on_stage[kFoe] == 1 && level(other,kFoe,kAtk) == 0 && level(other,kFoe,kDef) == 0 && battle_int_slot(other,kKey) == 1 && cursor(other) == cursor(root),
          "genuine replacement does not inherit transferred levels or disturb the actual typed verdict and RNG");
    const auto stronger = attack(*sibling);
    const Exact alternate(other);

    const Exact before(direct.context());
    const auto weaker = attack(*fork);
    CHECK(weaker < stronger && cursor(replay) == cursor(other),"same genuine variance makes the reflected Attack drop visible in later real damage");
    before.matches(direct.context(),"copied weaker attack cannot advance the straight control");
    CHECK_EQ(attack(direct),weaker,"independent actual weaker red agrees");
    Exact(direct.context()).matches(replay,"real continued HP, finite PP, stages, typed outcome, buckets, RNG and tape agree");
    for (int i : {0,1}) {
        if (i == 0) {
            drop(*fork,kFoe,kAtk);
            drop(direct,kFoe,kAtk);
        }
        reflect(*fork,1,1,i == 0);
        reflect(direct,1,1,i == 0);
        Exact(direct.context()).matches(replay,"continued genuine attack carrier and no-op reuse match straight play");
        parked.matches(root,"real repeated feedback cannot advance its mother");
        alternate.matches(other,"the true alternative replacement and damage stay isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
