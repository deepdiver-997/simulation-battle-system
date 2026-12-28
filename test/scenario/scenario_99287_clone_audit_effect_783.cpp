// Full 24513 and 17594 retain their genuine ward or boost-clear companion.
// Current native watcher reacts to actual lost positive levels, not an empty clear.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kAttack = 0, kTargetMax = 240;

int native_pink(int denominator) {
    // The current handler passes maxHP/denominator as percentage points, not HP.
    return kTargetMax*(kTargetMax/denominator)/100;
}
constexpr int kWard = 24513, kPhysical = 17594, kBoost = 20010, kClear = 10163, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kWard,kPhysical,kBoost,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"actual loss watcher holder",party,200,4,7000);
    const auto reserve = scenario::make_pet(1,"genuine loss watcher replacement",party,200,220,7000);
    const auto foe = scenario::make_pet(2,"actual level clear attacker",{kClear,kBoost,kBasic,kBasic,kBasic},150,180,kTargetMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int active(const BattleContext& ctx,int opened,int duration) {
    int handle = -1;
    for (const auto& [id,w] : ctx.event_center_.watchers()) {
        if (w.register_round+w.duration_rounds <= ctx.roundCount) continue;
        CHECK(handle < 0 && w.type == EventType::EVENT_STAT_CHANGED && w.owner == kOwner && w.register_round == opened &&
                  w.duration_rounds == duration && w.scope_ == WatcherScope::TEAM && !w.once && w.source_effect_id == 0 &&
                  w.clone_copyable && w.fn,"the intact original TEAM stat watcher has exact original expiry and owner");
        handle = id;
    }
    return handle;
}

void boost(auto& game,int side) {
    const auto& ctx = game.context();
    const int slot = side == kOwner ? 2 : 1;
    const auto& move = pet(ctx,side).skills[slot];
    check_native(move,4,{0,100,2});
    CHECK(move.id == kBoost && move.must_hit && move.maxPP == 15,"true source of a positive Attack stage retains original metadata");
    const auto rng = cursor(ctx);
    const int level = ctx.ability_levels[side][kAttack], pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    submit(game,kOwner,side == kOwner ? Action::SelectSkill : Action::Skip,side == kOwner ? slot : 0);
    submit(game,kFoe,side == kFoe ? Action::SelectSkill : Action::Skip,side == kFoe ? slot : 0);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && ctx.ability_levels[side][kAttack] == level+2 && pp-move.pp == 1 && rng == cursor(ctx),
          "only a real previous action supplies the exact positive stage to be cleared");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_TAKE_DAMAGE; }),0,
             "positive stat change does not trigger the actual loss watcher");
}

void open(Source& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == (slot == 0 ? kWard : kPhysical) && move.type == (slot == 0 ? SkillType::Attribute : SkillType::Physical) &&
              move.power == (slot == 0 ? 0 : 160) && move.must_hit && move.maxPP == 5 && move.priority == 0 && move.carryEffects.empty() &&
              hit.size() == 2 && hit[0].effect.id == (slot == 0 ? 48 : 85) && hit[1].effect.id == 783 &&
              EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect) &&
              hit[1].effect.args.owned_int_args == (slot == 0 ? std::vector{kOwner,kFoe,4,4} : std::vector{kOwner,kFoe,3,3}) &&
              hit[0].effect.args.owned_int_args == (slot == 0 ? std::vector{kOwner,kFoe,5} : std::vector{kOwner,kFoe}),
          "both complete native carriers preserve exact companion and watcher order, finite PP and true flags");
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount, pp = move.pp, foe_hp = pet(ctx,kFoe).hp();
    SbsRng witness(ctx.rng());
    if (slot == 1) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              foe_hp-pet(ctx,kFoe).hp() == red && (red > 0) == (slot == 1) && active(ctx,round,slot == 0 ? 4 : 3) > 0,
          "authentic original carrier opens one TEAM watch and no self-generated pink");
    if (slot == 0) CHECK(ctx.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT),
                         "original accompanying ward is really active");
    else CHECK(ctx.ability_levels[kFoe][kAttack] == 0 && ctx.ability_levels[kOwner][kAttack] == 4 && count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 1;
    }) == 1,"complete physical carrier's active companion actually transfers the opponent's prior positive stage");
}

struct Loss { int level,red,pink; bool operator==(const Loss&) const = default; };

Loss clear(auto& game,int expected) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,33,{});
    CHECK(move.id == kClear && !move.must_hit && move.accuracy == 100 && move.priority == 0 && move.maxPP == 15,
          "whole original enemy clear attack keeps its accuracy draw and finite PP");
    const int level = ctx.ability_levels[kOwner][kAttack], hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp();
    const int pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next();
    witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kFoe], pink = foe_hp-pet(ctx,kFoe).hp();
    CHECK_EQ(pink,expected,"783 cloned TEAM watcher deals the exact original pink after true stage loss");
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && ctx.ability_levels[kOwner][kAttack] == 0 &&
              red > 0 && hp-pet(ctx,kOwner).hp() == red && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "true hostile red, actual stat clear and reactive pink retain independent ledgers and dice");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == kAttack && e.level_delta == -level;
    }),int(level > 0),"the reaction source is the genuine raw Attack stage loss, not merely a cast");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::PERCENT) && e.amount == expected;
    }),int(expected > 0),"actual response pink is attributed to the watched side and lands only on qualifying reaction");
    std::cout << "783: round=" << round << " lost=" << level << " red=" << red << " pink=" << pink << std::endl;
    return {level,red,pink};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), physical(fixture(),1234u);
    for (auto* g : {&mother,&direct,&physical}) boost(*g,kOwner);
    boost(physical,kFoe);
    open(physical,1);
    CHECK(clear(physical,native_pink(3)).level == 4,"physical original variant pays its literal percent-point calculation after real loss");
    open(mother,0);
    open(direct,0);
    const auto& root = mother.context();
    const int handle = active(root,1,4);
    CHECK(handle > 0 && active(direct.context(),1,4) == handle,"true independently opened TEAM watcher lives at the first decision");
    const Exact parked(root);
    parked.matches(direct.context(),"genuine ward and prior live stage mirror independently");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(active(replay,1,4),handle,"actual clone retains the original live TEAM watcher handle");
    parked.matches(replay,"actual native companion and stage intact at admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && active(other,1,4) == handle && other.ability_levels[kOwner][kAttack] == 0 && cursor(other) == cursor(root),
          "genuine replacement leaves TEAM watcher active but does not bring old pet's positive Attack stage");
    boost(*sibling,kOwner);
    CHECK(clear(*sibling,native_pink(4)).level == 2,"true replacement's own new boost loss triggers the same native percent calculation");
    const Exact alternate(other);
    for (int round : {2,3,5}) {
        if (round == 5) {
            boost(*fork,kOwner);
            boost(direct,kOwner);
            CHECK(active(replay,1,4) < 0 && replay.roundCount == round,"the real new boost survives but the original watch has expired");
        }
        const Exact before(direct.context());
        const int expected = round == 2 ? native_pink(4) : 0;
        const auto actual = clear(*fork,expected);
        before.matches(direct.context(),"actual cloned response cannot advance independent play");
        const auto ref = clear(direct,expected);
        CHECK(actual == ref && actual.level == (round == 3 ? 0 : 2),"true empty clear and true clear after expiry both omit pink for different reasons");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, levels, raw timers, timing buckets, RNG and tape match");
        parked.matches(root,"actual watch response cannot mutate parked source");
        alternate.matches(other,"real different replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
