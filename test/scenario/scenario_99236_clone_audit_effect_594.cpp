// Real 31204 [594:280,50,7] declares Fatigue after the final red result,
// including genuine zero final red behind a faster 21509 immunity.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 31204, kGuard = 21509, kBasic = 10037;
constexpr int kFatigue = int(AbnormalStatusId::Fatigue), kLimit = 280;
constexpr unsigned kPass = 3u, kFail = 1234u, kMiss = 14u;

std::array<SeerRobot,2> fixture(bool strong,bool protected_target=false) {
    const auto owner = scenario::make_pet(1,"threshold caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,strong ? 460 : 100,6000);
    const auto foe = scenario::make_pet(2,"threshold target",{kGuard,kBasic,kBasic,kBasic,kBasic},protected_target ? 250 : 150,180,6000);
    const auto reserve = scenario::make_pet(3,"threshold target reserve",{kGuard,kBasic,kBasic,kBasic,kBasic},150,180,6800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw_timer(const BattleContext& ctx) { return ctx.abnormal_status_end_round[kFoe][kFatigue]; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real decision inputs complete exactly one round");
}

void bridges(const BattleContext& ctx,int round,bool landed) {
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
    for (const auto timing : {State::BATTLE_FIRST_AFTER_ACTION,State::BATTLE_SECOND_AFTER_ACTION}) {
        const ContinuousEffect* found = nullptr;
        for (const auto& [key,node] : ctx.skills_effects.at(timing,kOwner)) {
            if (node.source_id_ != 594) continue;
            CHECK(!found,"exactly one real 594 bridge exists per timing bucket");
            found = &node;
        }
        CHECK((found != nullptr) == landed,"original hit-only bridge remains physically present even if expired");
        if (!found) continue;
        const auto& e = *found->getEffect();
        CHECK(found->getTriggerState() == timing && found->owner() == kOwner && found->scope_ == EffectScope::ON_STAGE &&
                  found->valid_id_ == ctx.round_effect_valid_id[kOwner] && found->getRegisteredRound() == round &&
                  found->getDurationRounds() == 1 && !found->once_,"original duration, source, epoch, owner, scope and action timing");
        CHECK((e.id == 594 && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner,kFoe,kLimit,50,kFatigue} && e.args.owned_vec_offsets == std::vector{0} &&
               e.args.owned_vec_sizes == std::vector{5}),"both original bridges retain the exact self-owned payload and audited function identity");
    }
}

struct Hit { int accuracy, variance, red, raw, roll, timer; bool operator==(const Hit&) const = default; };

Hit opening(Source& game,bool gate,bool immune=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,594,{kLimit,50,kFatigue});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 150 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),
          "complete original 31204 preserves special damage, original hit chance and finite PP");
    if (immune) check_native(pet(ctx,kFoe).skills[0],170,{8});
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount, pp = move.pp, hp = pet(ctx,kFoe).hp();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100;
    const bool lands = accuracy < move.accuracy;
    const int variance = lands ? 217+witness.next()%39 : -1;
    turn(game,Action::SelectSkill,0,immune ? Action::SelectSkill : Action::Skip);
    const int red = hp-pet(ctx,kFoe).hp();
    const int raw = ctx.ws.raw_attack_damage[kOwner];
    CHECK((lands && red < kLimit) == gate && (!lands || raw > 0),"strict threshold uses actual final red, not the original raw attack value");
    if (immune) {
        CHECK(raw >= kLimit && red == 0 && lands,"genuine first-mover ward turns original over-threshold raw into zero final red");
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == EventType::EVENT_DAMAGE_IMMUNED && e.actor == kOwner && e.target == kFoe && e.amount == raw;
        }),1,"the actual 170 immunity is visible alongside the real successful hit");
    } else CHECK_EQ(red,lands ? raw : 0,"ordinary authentic lane has no red reduction");
    const int roll = gate ? witness.next()%100 : -1;
    const bool passed = gate && roll < 50;
    const int timer = raw_timer(ctx);
    CHECK(move.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              timer == (passed ? round+2 : 0),"only the actual qualifying landed attack consumes a true chance draw and may set a raw Fatigue timer");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kFatigue;
    }),int(passed),"exact original Fatigue application is distinct from hit, miss and immunity");
    bridges(ctx,round,lands);
    std::cout << "594: accuracy=" << accuracy << " variance=" << variance << " red=" << red << " raw=" << raw
              << " roll=" << roll << " timer=" << timer << std::endl;
    return {accuracy,variance,red,raw,roll,timer};
}

void swing(auto& game,bool blocked) {
    const auto& ctx = game.context();
    const auto& foe = pet(ctx,kFoe).skills[1];
    const int pp = foe.pp, hp = pet(ctx,kOwner).hp();
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::Skip,0,Action::SelectSkill,1);
    CHECK_EQ(foe.pp,pp-int(!blocked),"594 copied Fatigue stops actual opposing attack and PP spend");
    CHECK((pet(ctx,kOwner).hp() == hp) == blocked && ctx.rng().draw_count() == draws+int(!blocked),
          "only the genuinely permitted later attack wounds and consumes variance");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(false),kPass), direct(fixture(false),kPass), high(fixture(true),kPass);
    Source fail(fixture(false),kFail), miss(fixture(false),kMiss), blocked(fixture(true,true),kPass);
    const auto first = opening(mother,true), large = opening(high,false), zero = opening(blocked,true,true);
    CHECK(first == opening(direct,true) && first.red > 0 && first.timer > 0 && large.red >= kLimit && large.timer == 0 &&
              large.accuracy == first.accuracy && large.variance == first.variance && zero.raw == large.raw &&
              zero.red == 0 && zero.timer == first.timer && zero.roll == first.roll,
          "matching initial rolls show low-red success and true high-red rejection, including the separate genuine zero final lane");
    const auto rejected = opening(fail,true), fell_short = opening(miss,false);
    CHECK(rejected.red > 0 && rejected.roll >= 50 && rejected.timer == 0 && fell_short.red == 0 && fell_short.roll == -1,
          "true probability failure is separate from a natural hit miss, neither installs Fatigue");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent genuine low red and successful Fatigue roll agree");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::SelectSkill,1,Action::ChoosePet,1);
    CHECK(other.on_stage[kFoe] == 1 && raw_timer(other) == 0 && pet(other,kFoe).hp() < 6800 &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "actual replacement loses prior Fatigue and takes different genuine damage");
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    for (bool inhibited : {true,false}) {
        const Exact before(direct.context());
        swing(*fork,inhibited);
        before.matches(direct.context(),"the copied reaction and expiry do not advance straight play");
        swing(direct,inhibited);
        Exact(direct.context()).matches(replay,"matching real attempts preserve HP, PP, timers, buckets, RNG and tape");
        parked.matches(root,"actual copied Fatigue consumption cannot affect the source");
        alternate.matches(other,"matching inputs cannot wound the genuine alternate roster slot");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
