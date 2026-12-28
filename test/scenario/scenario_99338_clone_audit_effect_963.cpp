// Native 30111 keeps true break and first-mover fixed damage beside the boost-gated drain.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 963, kFull = 30111, kNatural = 30287, kBoost = 20010;
constexpr int kWindow = 20355, kWound = 28849, kBasic = 10037, kMax = 7200, kTarget = 15000, kFresh = 12300;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual boost-gated drain caster",{kFull,kNatural,kBoost,kBasic,kBasic},210,220,kMax);
    const auto bar = std::array{kWindow,kWound,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"actual round window and prior wound source",bar,150,180,kTarget);
    const auto fresh = scenario::make_pet(2,"genuine different maximum target",bar,150,180,kFresh);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,fresh,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void prepare(Source& game,bool boosted) {
    const auto& ctx = game.context();
    const auto& boost = pet(ctx,kOwner).skills[2];
    const auto& wound = pet(ctx,kFoe).skills[1];
    const auto& window = pet(ctx,kFoe).skills[0];
    check_native(boost,4,{0,100,2});
    check_native(wound,28,{2});
    check_native(window,58,{2});
    CHECK(boost.id == kBoost && wound.id == kWound && window.id == kWindow && boost.must_hit && wound.must_hit && window.must_hit,
          "actual original positive, wound and window sources preserve exact native no-roll flags");
    const auto rng = cursor(ctx);
    submit(game,kOwner,boosted ? Action::SelectSkill : Action::Skip,2);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,0);
    fresh_decision(ctx);
    CHECK(boost.pp == boost.maxPP-int(boosted) && wound.pp == wound.maxPP-1 && window.pp == window.maxPP-1 &&
              pet(ctx,kOwner).hp() == kMax/2 && ctx.has_round_effects(kFoe) && ctx.ability_levels[kOwner][0] == (boosted ? 2 : 0) && cursor(ctx) == rng,
          "genuine independent prior actions establish real wound and window as well as optional positive stage");
}

struct Hit { int red,fixed,heal; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool swap=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        const auto ids = std::array{180,405,kEffect};
        const auto args = std::array{std::vector{kOwner,kFoe},std::vector{kOwner,kFoe,300},std::vector{kOwner,kFoe,3}};
        CHECK(hit.size() == ids.size() && move.id == kFull && move.must_hit && move.accuracy == 95 && move.priority == 0 && move.maxPP == 5 && move.power == 160,
              "complete original physical attack retains all co-carriers, native PP and actual hit flags");
        for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                             EffectFactory::is_clone_audited(hit[i].effect),"entire original ordered branch retains actual owned operands and function audit identities");
    } else if (slot == 1) {
        check_native(move,kEffect,{3});
        CHECK(move.id == kNatural && !move.must_hit && move.accuracy == 95 && move.maxPP == 5 && move.power == 150,
              "genuine isolated natural carrier retains original miss gate");
    } else CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"actual differently selected ordinary attack has no drain");
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const int self = pet(ctx,kOwner).hp(), hp = target.hp(), old_hp = old.hp(), pp = move.pp;
    const bool breaks = slot == 0 && !swap && ctx.has_round_effects(kFoe);
    const int drain = slot < 2 && !miss && ctx.ability_levels[kOwner][0] > 0 ? (swap ? kFresh : kTarget)/3 : 0;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    if (!move.must_hit) CHECK((rng.next()%100 >= move.accuracy) == miss,"actual original natural hit decision does not fake hit flags");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int separate = slot == 0 && !ctx.is_second_mover(kOwner) ? 300 : 0;
    const int red = ctx.ws.raw_attack_damage[kOwner], heal = pet(ctx,kOwner).hp()-self;
    CHECK((red > 0) == !miss && hp-target.hp() == red+separate+drain && heal == std::min(kMax-self,drain) && pp-move.pp == 1 &&
              cursor(ctx) == std::pair(rng.state(),rng.draw_count()),"native original red, independent first-mover fixed and genuine max-HP drain remain separate");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_BREAK && e.target == kFoe; }),int(breaks),
             "actual separate full-carrier break only fires on real preexisting target window");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == -1 && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == separate;
    }),int(separate > 0),"actual 405 native fixed event is not an attributed 963 drain");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == drain;
    }),int(drain > 0),"actual genuine 963 debit is its own precise native event");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp,"actual replacement has distinct maximum HP and never changes prior target HP");
    return {red,drain,heal};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), empty(fixture(),1234u), missed(fixture(),14u);
    for (auto* g : {&mother,&direct,&missed}) prepare(*g,true);
    prepare(empty,false);
    const auto native = cast(mother,0), ref = cast(direct,0), no_boost = cast(empty,0), miss = cast(missed,1,false,true);
    CHECK(native == ref && native.fixed == 5000 && native.heal == 3600 && no_boost.fixed == 0 && no_boost.heal == 0 && miss.fixed == 0 && miss.red == 0,
          "actual complete true boosted attack pays one-third and capped healing; unboosted attack and true miss do not drain");
    const auto& root = mother.context();
    const int target = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"independent prior boosted attack and original separate break and fixed damage match actual post-drain decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),target,"963 clone retains the actual separate boost-gated target debit");
    parked.matches(replay,"original genuine successful native drain and distinct co-carriers survive valid cloning");
    auto sibling = mother.clone();
    const auto alternate = cast(*sibling,0,true);
    const Exact other(sibling->context());
    for (int slot : {0,3}) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,slot);
        if (slot == 0) CHECK(actual.red == alternate.red && actual.fixed == 5000 && alternate.fixed == 4100 && actual.heal == 0 && alternate.heal == 0,
                             "same original red uses real distinct target maximums while genuine full caster has no recovery");
        before.matches(direct.context(),"advancing original actual clone cannot advance independent play");
        CHECK(actual == cast(direct,slot),"original second actual native drain and true ordinary continuation match independently");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, raw stages, timers, buckets, RNG and complete tape match");
        parked.matches(root,"actual copied target loss cannot modify original already-drained outcome");
        other.matches(sibling->context(),"actual new target and different max-drain branch stay independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
