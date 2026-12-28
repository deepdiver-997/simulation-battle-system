// Whole 19996 keeps native fixed life recovery independent of its later enemy heal seal.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1022, kFull = 19996, kGain = 20043, kWound = 28849;
constexpr int kHeal = 20309, kBasic = 10037, kMax = 7200, kTarget = 12800;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual transfer and fixed recovery caster",{kFull,kBasic,kBasic,kBasic,kBasic},220,220,kMax);
    const auto bar = std::array{kGain,kWound,kHeal,kBasic,kBasic};
    const auto b = scenario::make_pet(2,"actual stage and later recovery recipient",bar,155,180,kTarget);
    const auto fresh = scenario::make_pet(2,"actual fresh transfer control",bar,155,180,kTarget);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({b,fresh,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void prepare(Source& game,bool boost) {
    const auto& ctx = game.context();
    const auto& wound = pet(ctx,kFoe).skills[1];
    const auto& gain = pet(ctx,kFoe).skills[0];
    check_native(wound,28,{2});
    check_native(gain,4,{2,100,1});
    CHECK(wound.id == kWound && gain.id == kGain && wound.must_hit && gain.must_hit,"genuine original prior wound and distinct donor use native rules and PP");
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,boost ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == 2 && pet(ctx,kOwner).hp() == kMax/2 && gain.pp == gain.maxPP-int(boost) && wound.pp == 1 &&
              ctx.ability_levels[kFoe][2] == int(boost) && cursor(ctx) == rng,"actual prior true wound and optional positive stage arise independently in real battle");
}

struct Hit { int red,fixed,heal; bool operator==(const Hit&) const = default; };

Hit open(auto& game,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kFull && move.type == SkillType::Physical && move.power == 85 && move.accuracy == 100 && !move.must_hit &&
              move.priority == 3 && move.maxPP == 20 && hit.size() == 2 && hit[0].effect.id == kEffect && hit[1].effect.id == 679 &&
              hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,300}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,2}) &&
              EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),
          "whole true native carrier preserves exact regular hit flag, PP and separate heal seal");
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const int self = pet(ctx,kOwner).hp(), target_hp = target.hp(), old_hp = old.hp(), pp = move.pp, own_stage = ctx.ability_levels[kOwner][2];
    const bool moved = !swap && ctx.ability_levels[kFoe][2] > 0;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    CHECK(rng.next()%100 < move.accuracy,"native not-must-hit consumes original 100 accuracy roll");
    rng.next();
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner], fixed = target_hp-target.hp()-red, heal = pet(ctx,kOwner).hp()-self;
    CHECK(red > 0 && fixed == (moved ? 300 : 0) && heal == std::min(fixed,kMax-self) && pp-move.pp == 1 &&
              ctx.ability_levels[kOwner][2] == own_stage+int(moved) && ctx.ability_levels[kFoe][2] == 0 &&
              ctx.is_immune(kFoe,ImmunityType::HEAL_BLOCK,State::BATTLE_FIRST_SKILL_EFFECT) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "actual native transfer, genuine red, exact fixed debit, applied own recovery and independent enemy seal settle separately");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == -1 && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == fixed;
    }),int(moved),"only actual boost transfer emits separate native fixed damage event");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 1;
    }),int(moved),"true positive stage donation is independent of native heal block");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp,"actual replacement keeps older wounded target and transfer-free recipient distinct");
    return {red,fixed,heal};
}

int heal(auto& game,bool blocked) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[2];
    check_native(move,43,{3});
    CHECK(move.id == kHeal && move.maxPP == 10 && move.must_hit,"genuine target uses original recovery skill, never synthetic HP");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,2);
    fresh_decision(ctx);
    const int amount = pet(ctx,kFoe).hp()-hp;
    CHECK(pp-move.pp == 1 && amount == (blocked ? 0 : std::min(kTarget-hp,kTarget/3)) && cursor(ctx) == rng,
          "genuine separate retained heal block absorbs only original target healing and then naturally expires");
    return amount;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG match");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), empty(fixture(),1234u);
    prepare(mother,true);
    prepare(direct,true);
    prepare(empty,false);
    const auto first = open(mother), ref = open(direct), none = open(empty);
    CHECK(first == ref && first.red == none.red && first.fixed == 300 && first.heal == 300 && none.fixed == 0 && none.heal == 0,
          "actual original boost transfer and recovery are distinct from same real red and independent seal on unboosted target");
    const auto& root = mother.context();
    const int target = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"actual independent red, transferred level, separate fixed, actual heal and original ward agree");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),target,"1022 clone retains the actual fixed debit paid by the transfer-gated drain");
    parked.matches(replay,"actual exact independent 1022 and genuine original companion seal survive admission");
    auto sibling = mother.clone();
    CHECK(open(*sibling,true).fixed == 0,"actual new target using same selected skill has no prior stage to transfer or heal from");
    const Exact alternative(sibling->context());
    for (bool blocked : {true,false}) {
        const Exact before(direct.context());
        const int amount = heal(*fork,blocked);
        before.matches(direct.context(),"real advancing copied ward cannot advance native independent game");
        const int expected = heal(direct,blocked);
        CHECK_EQ(amount,expected,"real independent healing while covered and later expired produces exact same amount");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, levels, raw timers, timing buckets, RNG and full tape agree");
        parked.matches(root,"genuine copied drain and independent seal do not change source");
        alternative.matches(sibling->context(),"genuine different recipient remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
