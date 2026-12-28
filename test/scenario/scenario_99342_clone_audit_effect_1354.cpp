// Genuine 32330 retains native transfer, point drain, six raw drops and independent 776 future red.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1354, kFull = 32330, kGain = 20043, kWound = 28849, kWard = 20012, kBasic = 10037;
constexpr int kMax = 7200, kTarget = 14000;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual conditional transfer caster",{kFull,kBasic,kBasic,kBasic,kBasic},210,215,kMax);
    const auto bar = std::array{kGain,kWound,kWard,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"native positive donor and real drop ward",bar,150,180,kTarget);
    const auto fresh = scenario::make_pet(2,"genuine target with intact stages",bar,150,180,kTarget);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,fresh,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void prep(Source& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    if (slot == 0) check_native(move,4,{2,100,1});
    if (slot == 1) check_native(move,28,{2});
    if (slot == 2) check_native(move,47,{5});
    const auto ids = std::array{kGain,kWound,kWard};
    CHECK(move.id == ids[slot] && move.must_hit,"real native preparatory clone input uses complete unchanged original slots");
    const int pp = move.pp, self = pet(ctx,kOwner).hp(), prior_stage = ctx.ability_levels[kFoe][2];
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && self-pet(ctx,kOwner).hp() == (slot == 1 ? kMax/2 : 0) && ctx.ability_levels[kFoe][2]-prior_stage == int(slot == 0) &&
              cursor(ctx) == rng,"real prep produces true wound, independent gain, or no ordinary red");
    if (slot == 2) CHECK(ctx.is_immune(kFoe,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT),"real drop immunity remains its own original state");
}

void cast(Source& game,bool donate,bool ward=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kFull && move.type == SkillType::Physical && move.power == 85 && move.accuracy == 95 && !move.must_hit &&
              move.priority == 3 && move.maxPP == 20 && hit.size() == 2 && hit[0].effect.id == kEffect && hit[1].effect.id == 776 &&
              hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,300,1}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,2}) &&
              EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),
          "complete genuine carrier preserves original 1354 plus 776 ordering, owned args, natural hit and PP");
    const int self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    CHECK((rng.next()%100 >= move.accuracy) == miss,"genuine native natural ticket determines hit or original miss");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const bool moved = donate && !miss;
    const int red = ctx.ws.raw_attack_damage[kOwner], fixed = moved ? 300 : 0;
    CHECK((red > 0) == !miss && target-pet(ctx,kFoe).hp() == red+fixed && pet(ctx,kOwner).hp()-self == fixed && pp-move.pp == 1 &&
              ctx.ability_levels[kOwner][2] == int(moved) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "actual red, real native transfer, original separate point drain recovery and finite PP are independently visible");
    for (int i=0; i<6; ++i) CHECK_EQ(ctx.ability_levels[kFoe][i],moved && !ward ? -1 : i == 2 && donate && !moved ? 1 : 0,
                                    "real transfer changes original donor stage before six distinct genuine drops, unless protected");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == -1 && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == 300;
    }),int(moved),"native 300 damage is separate from true red and all-stage drops");
    for (int stat=0; stat<6; ++stat) {
        const int expected = int(moved && stat == 2)+int(moved && !ward);
        CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == stat && e.level_delta == -1;
        }),expected,"native transfer emits one Special Attack decrement, separate from the six real drops which respect the ward");
    }
}

struct Hit { int red,raw; bool operator==(const Hit&) const = default; };

Hit next(auto& game,bool amplified,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[1];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"genuine ordinary next physical attack has no independent damage modifier");
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const int old_hp = old.hp(), hp = target.hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    rng.next();
    submit(game,kOwner,Action::SelectSkill,1);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int red = hp-target.hp(), raw = ctx.ws.raw_attack_damage[kOwner];
    CHECK_EQ(ctx.ws.damage_add_pct[kOwner],amplified ? 100 : 0,"actual native 776 adds its original red multiplier independently of lowered defense at next decision " << ctx.roundCount);
    CHECK(red > 0 && pp-move.pp == 1 && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "actual native continued red consumes only finite PP and real variance");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"real landed damage event precisely matches actual HP debit under independent co-carrier");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp && ctx.ability_levels[kFoe][1] == 0,
                    "genuine fresh target retains its own defense and leaves old target physically untouched");
    return {red,raw};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact timers and RNG");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), ward(fixture(),1234u), empty(fixture(),1234u), miss(fixture(),14u);
    for (auto* g : {&mother,&direct,&ward,&miss}) { prep(*g,1); prep(*g,0); }
    prep(ward,2);
    cast(mother,true);
    cast(direct,true);
    cast(ward,true,true);
    cast(empty,false);
    cast(miss,true,false,true);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"separate original same-seed true gain and six-stage loss reproduce all state exactly");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kFoe][1],-1,"1354 clone retains the actual original post-transfer Defense drop");
    parked.matches(replay,"legal copied real target stages, original red and fixed heal preserve exact state");
    auto sibling = mother.clone();
    const auto different_hit = next(*sibling,true,true);
    const Exact different(sibling->context());
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const auto actual = next(*fork,i==0);
        if (i == 0) CHECK(actual.red > different_hit.red,"same true variance plus same native co-carrier shows actual prior defense drop raises real red");
        before.matches(direct.context(),"actual copied later attacks do not advance unrelated independent battle");
        CHECK(actual == next(direct,i==0),"real next amplified hit and native expiry both match independent continuation");
        Exact(direct.context()).matches(replay,"actual HP, PP, levels, raw timers, buckets, RNG and complete tape match");
        parked.matches(root,"actual copied stage effects cannot change original battle");
        different.matches(sibling->context(),"actual fresh target result remains independently isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
