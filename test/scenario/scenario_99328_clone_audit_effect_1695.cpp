// Whole 27914 retains two real 1695 settlement slots, 946 and original future priority.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1695, kFull = 27914, kHalf = 28849, kBasic = 10037, kFast = 10630;
constexpr int kMax = 7200, kTarget = 16800;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kFull,kBasic,kBasic,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual initialized heal-and-pink caster",bar,215,220,kMax);
    const auto reserve = scenario::make_pet(1,"actual different untouched replacement",bar,215,220,kMax);
    const auto foe = scenario::make_pet(2,"actual wound and natural +3 attack",{kHalf,kBasic,kFast,kBasic,kBasic},150,180,kTarget);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* node(const BattleContext& ctx,State timing) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,item] : ctx.skills_effects.at(timing,kOwner)) {
        if (item.source_id_ != kEffect || item.isExpired(ctx.roundCount) || item.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *item.getEffect();
        const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT);
        CHECK_EQ(item.getRegisteredRound(),2,"original 1695 nominal next-round registration stays unchanged despite real opener settlement");
        CHECK(!found && item.getDurationRounds() == 4 && item.scope_ == EffectScope::ON_STAGE &&
                  item.owner() == kOwner && !item.once_ && item.getTriggerState() == timing && e.id == kEffect &&
                  e.logic == cast[1].effect.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector({kOwner,kFoe,3,3}) &&
                  e.args.owned_vec_offsets == std::vector({0}) && e.args.owned_vec_sizes == std::vector({4}),
              "real native cloned settlement slot retains its precise trigger, epoch, scope, duration and owned argument group");
        found = &item;
    }
    return found;
}

void open(Source& game) {
    const auto& ctx = game.context();
    const auto& wound = pet(ctx,kFoe).skills[0];
    check_native(wound,28,{2});
    CHECK(wound.id == kHalf && wound.must_hit && wound.priority == 1 && wound.maxPP == 2,"source of true real wound uses unchanged native metadata");
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(pet(ctx,kOwner).hp() == kMax/2 && wound.pp == 1 && cursor(ctx) == rng,"true half-HP wound is produced by a legal real action");
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto ids = std::array{946,kEffect,843};
    const auto args = std::array{std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,4,3,3},std::vector{kOwner,kFoe,2,2}};
    CHECK(move.id == kFull && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 95 && move.priority == 0 && move.maxPP == 5 &&
              move.carryEffects.empty() && hit.size() == ids.size(),"whole native 27914 retains genuine attribute-only flags and finite PP");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                         EffectFactory::is_clone_audited(hit[i].effect),"all original ordered co-carriers and owned inputs match real DB");
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == 2 && move.pp == 4 && pet(ctx,kOwner).hp() == kMax/2+kMax/3 && pet(ctx,kFoe).hp() == kTarget-kMax/3 && cursor(ctx) == rng,
          "original native opener really heals prior wound and deals exactly equal existing percentage pink");
    for (int i=0; i<6; ++i) CHECK_EQ(ctx.ability_levels[kOwner][i],2,"actual rendered first 946 co-carrier doubles original gains at lower current HP");
    CHECK(node(ctx,kFirst) && node(ctx,kSecond),"both genuine independent action settlement slots are live before clone");
}

struct Hit { int red,in,pink,heal; bool operator==(const Hit&) const = default; };

Hit next(auto& game,int foe_slot,bool live_window,bool first) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[1];
    const auto& foe = pet(ctx,kFoe).skills[foe_slot];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty() &&
              (foe_slot == 0 || (foe.id == (foe_slot == 1 ? kBasic : kFast) && foe.priority == (foe_slot == 1 ? 0 : 3) && foe.carryEffects.empty())),
          "original true selected ordinary and +3 fast actions retain genuine finite natural hit behavior");
    const int self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp, opposing_pp = foe.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    rng.next();
    if (foe_slot > 0) {
        if (!foe.must_hit) CHECK(rng.next()%100 < foe.accuracy,"genuine original +3 attack lands naturally");
        rng.next();
    }
    submit(game,kOwner,Action::SelectSkill,1);
    submit(game,kFoe,foe_slot > 0 ? Action::SelectSkill : Action::Skip,foe_slot);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner], in = ctx.ws.raw_attack_damage[kFoe];
    const int missing = kMax-self+(first ? 0 : in);
    const int healed = live_window ? std::min(kMax/3,missing) : 0;
    const int pink = live_window ? (missing == 0 ? kMax/3 : healed) : 0;
    CHECK_EQ(target-pet(ctx,kFoe).hp()-red,pink,"1695 copied original action-slot bridge pays the actual wound-or-full percentage result");
    CHECK(red > 0 && (in > 0) == (foe_slot > 0) && pet(ctx,kOwner).hp()-self == healed-in && pp-move.pp == 1 &&
              opposing_pp-foe.pp == int(foe_slot > 0) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "native attack, original co-carrier recovery and exact regular RNG advance as independently expected");
    if (foe_slot > 0) CHECK(ctx.is_second_mover(kOwner) != first,"original opposing speed and priority select the actual specific settlement slot");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::PERCENT_VALUE) && e.amount == pink;
    }),int(pink > 0),"real original wound or healthy bonus has one precise native event separate from actual red");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == healed;
    }),int(healed > 0),"healthy branch never emits actual native recovery; wound branch records the genuine amount");
    return {red,in,pink,healed};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": same raw timers and RNG");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u);
    open(mother);
    open(direct);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"exact independent wound and original native recovery window state reproduced");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(node(replay,kFirst) && node(replay,kSecond),"successful clone retains both real active buckets in original owner");
    parked.matches(replay,"original exact native double-slot state survives admission");
    auto sibling = mother.clone();
    const auto& alternative = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(alternative);
    CHECK(alternative.on_stage[kOwner] == 1 && !node(alternative,kFirst) && !node(alternative,kSecond) && cursor(alternative) == cursor(root),
          "actual replacement clears both original on-stage slots without advancing RNG");
    next(*sibling,0,false,true);
    const Exact other(alternative);
    for (int i=0; i<5; ++i) {
        const Exact before(direct.context());
        const int opposing = i == 0 ? 1 : i == 1 ? 2 : 0;
        const auto actual = next(*fork,opposing,i<4,i!=1);
        if (i == 0) CHECK(actual.pink == 1200 && actual.heal == 1200,"actual first probe recovers existing partial deficit before incoming normal red");
        if (i == 1) CHECK(actual.in > 0 && actual.heal == actual.pink && actual.pink > 0,"actual later probe heals true earlier red before equal pink");
        if (i == 2) CHECK(actual.heal == 0 && actual.pink == kMax/3,"true full HP uses original conversion rather than no-effect recovery");
        before.matches(direct.context(),"actual differing live cloned probes cannot advance isolated original replay");
        CHECK(actual == next(direct,opposing,i<4,i!=1),"genuine first or later slot, full HP and expiry output match independently");
        Exact(direct.context()).matches(replay,"genuine HP, PP, stages, raw timers, buckets, RNG and full tape match");
        parked.matches(root,"original owner state remains untouched");
        other.matches(alternative,"actual switched sibling independently stays ordinary");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
