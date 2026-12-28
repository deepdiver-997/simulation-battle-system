// Native 29132 uses separately owned pre-boost negative stages, real 597 drain and actual priority.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1856, kFull = 29132, kBasic = 10037;
constexpr int kGrowl = 20002, kDrain = 20343, kLowerSpecial = 20051, kFast = 11043, kMax = 7200, kFoeHp = 24000;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kFull,kBasic,kBasic,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"actual native pre-boost negative stages",bar,215,220,kMax);
    const auto fresh = scenario::make_pet(1,"actual replacement with no inherited positive",bar,215,220,kMax);
    const auto foe = scenario::make_pet(2,"actual debuffs and distinct incoming priority",{kGrowl,kLowerSpecial,kDrain,kFast,kBasic},150,180,kFoeHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,fresh,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void prepare(Source& game,bool debuffed) {
    const auto& ctx = game.context();
    for (int slot=0; slot<3; ++slot) {
        const auto& move = pet(ctx,kFoe).skills[slot];
        if (slot == 0) check_native(move,5,{0,100,-1});
        if (slot == 1) check_native(move,5,{2,100,-2});
        if (slot == 2) check_native(move,28,{5});
        const auto ids = std::array{kGrowl,kLowerSpecial,kDrain};
        CHECK(move.id == ids[slot] && move.accuracy == 100 && !move.must_hit,"actual native two distinct stat drops and wound use real 100 accuracy with a draw");
        const int pp = move.pp;
        SbsRng rng(ctx.rng());
        if (debuffed || slot == 2) rng.next();
        submit(game,kOwner,Action::Skip);
        submit(game,kFoe,debuffed || slot == 2 ? Action::SelectSkill : Action::Skip,slot);
        fresh_decision(ctx);
        CHECK(pp-move.pp == int(debuffed || slot == 2) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
              "real negative level setup consumes finite PP and exact regular RNG, or genuinely skips");
    }
    CHECK(ctx.ability_levels[kOwner][0] == (debuffed ? -1 : 0) && ctx.ability_levels[kOwner][2] == (debuffed ? -2 : 0) &&
              pet(ctx,kOwner).hp() == kMax-kMax/5,"actual true wound and independent raw negative stages present or absent before cast");
}

void cast(Source& game,bool debuffed) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto ids = std::array{kEffect,597,843};
    const auto args = std::array{std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,4,3},std::vector{kOwner,kFoe,2,2}};
    CHECK(move.id == kFull && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 95 && move.priority == 0 &&
              move.maxPP == 5 && move.carryEffects.empty() && hit.size() == ids.size(),"genuine complete carrier retains original metadata and full native clauses");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                         EffectFactory::is_clone_audited(hit[i].effect),"all original owned operands and source order preserved");
    const int self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && kMax-self == kMax/5 && pet(ctx,kOwner).hp() == kMax && target-pet(ctx,kFoe).hp() == kFoeHp/3 &&
              cursor(ctx) == rng,"preserved co-carrier really takes old target HP and heals the genuine prior deficit");
    for (int i=0; i<6; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i],1,"actual native base gain and negative-specific bonus land on correct real slots");
        const int events = 1+int(debuffed && (i == 0 || i == 2));
        CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == i && e.level_delta > 0;
        }),events,"native evidence distinguishes extra gain from simply starting healthy");
    }
    if (debuffed) CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == 2 && e.level_delta == 2;
    }),1,"real special Attack raw -2 yields exact extra +2 after original +1");
}

struct Hit { int red,in,direct; bool operator==(const Hit&) const = default; };

Hit next(auto& game,bool attack,bool boosted,bool draining) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[1];
    const auto& fast = pet(ctx,kFoe).skills[3];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && fast.id == kFast && fast.must_hit && fast.priority == 1,
          "real actual follow-ups and +1 opponent native priority retain original metadata");
    const int self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp, opponent = fast.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    rng.next();
    if (attack) rng.next();
    submit(game,kOwner,attack ? Action::SelectSkill : Action::Skip,int(attack));
    submit(game,kFoe,Action::SelectSkill,3);
    fresh_decision(ctx);
    const int fixed = draining ? kFoeHp/3 : 0;
    const int red = ctx.ws.raw_attack_damage[kOwner], incoming = ctx.ws.raw_attack_damage[kFoe];
    CHECK(target-pet(ctx,kFoe).hp() == red+fixed && self-pet(ctx,kOwner).hp() == incoming && (red > 0) == attack && incoming > 0 &&
              pp-move.pp == int(attack) && opponent-fast.pp == 1 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "real follow-up keeps true red, original full-health native drain and finite PP independently accounted");
    if (attack) CHECK((!ctx.is_second_mover(kOwner)) == boosted && ctx.ws.preemptive_level[kOwner] == (boosted ? 2 : 0),
                      "actual real order demonstrates native preserved 843 and expiry");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == fixed;
    }),int(draining),"original actual 597 debit remains independent of retained 1856 stage");
    return {red,incoming,fixed};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and exact RNG match");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), healthy(fixture(),1234u);
    for (auto* game : {&mother,&direct}) {
        prepare(*game,true);
        cast(*game,true);
    }
    prepare(healthy,false);
    cast(healthy,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent true negatives and original gain produce identical decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][0],1,"1856 clone retains the actual extra Attack recovered from a true negative stage");
    parked.matches(replay,"native loss recovery and separately active co-carriers survive successful copying");
    auto sibling = mother.clone();
    const auto& alternative = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(alternative);
    CHECK(alternative.on_stage[kOwner] == 1 && alternative.ability_levels[kOwner][0] == 0 && cursor(alternative) == cursor(root),
          "genuine owner switch independently removes original bonus and future slots");
    const auto replaced = next(*sibling,true,false,false);
    CHECK(replaced.red > 0 && replaced.direct == 0,"actual fresh replacement deals ordinary red without old drain");
    const Exact other(alternative);
    for (int i=0; i<4; ++i) {
        const Exact before(direct.context());
        const bool attack = i == 0 || i == 3;
        const auto actual = next(*fork,attack,i<2,i==0);
        before.matches(direct.context(),"genuine copied stages and co-carriers cannot advance independent battle");
        CHECK(actual == next(direct,attack,i<2,i==0),"independent replay matches true changed attack, Skip and eventual expiry");
        Exact(direct.context()).matches(replay,"real HP, finite PP, stages, status timers, buckets, RNG and complete tape agree");
        parked.matches(root,"origin retains active windows and actual +1 after four clone turns");
        other.matches(alternative,"actual separately selected replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
