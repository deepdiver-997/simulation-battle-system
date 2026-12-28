// Real 11662 [36:15] has separate natural accuracy, red variance and
// nonlethal-hit execution draw. Clone at the resulting real forced choice.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 11662, kBasic = 10037, kMax = 6600;
constexpr unsigned kPass = 8u, kFail = 1234u, kMiss = 14u;

std::array<SeerRobot,2> fixture(bool red_lethal=false) {
    const auto owner = scenario::make_pet(1,"execution caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,210,6500);
    const std::array<int,5> attacks{kBasic,kBasic,kBasic,kBasic,kBasic};
    const auto lead = scenario::make_pet(2,"execution lead",attacks,140,180,red_lethal ? 110 : kMax);
    const auto left = scenario::make_pet(3,"execution left",attacks,140,210,5200);
    const auto right = scenario::make_pet(4,"execution right",attacks,140,250,7300);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({lead,left,right,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void forced(const BattleContext& ctx) {
    CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.current_player_id_ == kFoe &&
              ctx.on_stage[kFoe] == 0 && ctx.is_death_registered(kFoe,0) && ctx.last_damage_actor[kFoe][0] == kOwner,
          "real attributed defeat leaves the FSM at the forced replacement choice");
}

void bridges(const BattleContext& ctx,int round,bool lands) {
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
    for (const auto timing : {State::BATTLE_FIRST_AFTER_ACTION,State::BATTLE_SECOND_AFTER_ACTION}) {
        const ContinuousEffect* found = nullptr;
        for (const auto& [key,node] : ctx.skills_effects.at(timing,kOwner)) {
            if (node.source_id_ != 36) continue;
            CHECK(!found,"one original probe per after-action bucket");
            found = &node;
        }
        CHECK((found != nullptr) == lands,"hit branch retains original two execution probes, never on natural miss");
        if (!found) continue;
        const auto& e = *found->getEffect();
        CHECK(found->getTriggerState() == timing && found->owner() == kOwner && found->scope_ == EffectScope::ON_STAGE &&
                  found->valid_id_ == ctx.round_effect_valid_id[kOwner] && found->getRegisteredRound() == round &&
                  found->getDurationRounds() == 1 && !found->once_,"the original probes retain both timings, owner, epoch and lifespan");
        CHECK((e.id == 36 && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner,kFoe,15} && e.args.owned_vec_offsets == std::vector{0} &&
               e.args.owned_vec_sizes == std::vector{3}),"both exact original three-int payloads preserve audited function identity");
    }
}

struct Hit { int accuracy, variance, red, roll, post_red_hp; bool operator==(const Hit&) const = default; };

Hit opening(Source& game,bool lethal_red,bool executes) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,36,{15});
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 150 && move.accuracy == 95 && !move.must_hit &&
              move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),
          "genuine original full move has separate accuracy and original execution probability, finite PP and no extra clause");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100;
    const bool lands = accuracy < move.accuracy;
    const int variance = lands ? 217+witness.next()%39 : -1;
    submit(game,kOwner,Action::SelectSkill,0);
    submit(game,kFoe,Action::Skip);
    const int raw = ctx.ws.raw_attack_damage[kOwner], red = lands ? std::min(hp,raw) : 0;
    CHECK((hp == red) == lethal_red && (!lands || raw > 0),"ordinary actual red alone determines whether the target survives to the chance gate");
    const int roll = lands && !lethal_red ? witness.next()%100 : -1;
    CHECK((roll >= 0 && roll < 15) == executes && move.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "only an actual surviving target after a true hit consumes the natural execution draw");
    const bool defeated = lethal_red || executes;
    if (defeated) forced(ctx); else fresh_decision(ctx);
    CHECK_EQ(pet(ctx,kFoe).hp(),defeated ? 0 : hp-red,"HP from normal damage and actual force-zero is not conflated");
    std::vector<EventType> sequence;
    count_events(ctx,from,[&](const auto& e) {
        if (e.actor != kOwner || e.target != kFoe) return false;
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == int(DamageKind::NORMAL)) {
            CHECK_EQ(e.amount,red,"genuine landed red is capped to the initial victim HP");
            sequence.push_back(e.type);
        } else if (e.type == EventType::EVENT_HP_TO_ZERO) {
            CHECK(e.amount == hp-red && e.amount > 0 && !e.blocked && e.state == int(State::BATTLE_FIRST_AFTER_ACTION),
                  "the native force-zero event records genuine positive HP after landed red at its original timing");
            sequence.push_back(e.type);
        } else if (e.type == EventType::EVENT_OPPONENT_DEFEATED) {
            CHECK(e.slot == 0,"the actual defeat episode belongs to the real lead roster slot");
            sequence.push_back(e.type);
        }
        return false;
    });
    std::vector<EventType> expected;
    if (lands) expected.push_back(EventType::EVENT_TAKE_DAMAGE);
    if (executes) expected.push_back(EventType::EVENT_HP_TO_ZERO);
    if (defeated) expected.push_back(EventType::EVENT_OPPONENT_DEFEATED);
    CHECK(sequence == expected,"real tape keeps normal red, native force-zero and defeated outcomes distinct and ordered");
    bridges(ctx,round,lands);
    std::cout << "36: accuracy=" << accuracy << " variance=" << variance << " red=" << red << " roll=" << roll
              << " post-red HP=" << hp-red << " forced=" << defeated << std::endl;
    return {accuracy,variance,red,roll,hp-red};
}

std::unique_ptr<BattleCloneBranch> copy_defeat(Source& game) {
    auto& ctx = game.context();
    std::string error;
    std::lock_guard lock(ctx.run_mutex);
    auto copy = BattleClone::owned_at_decision(ctx,error);
    CHECK(copy,"real forced replacement after genuine execution admits cloning: " << error);
    return copy;
}

void replace(auto& game,int slot) {
    const auto& ctx = game.context();
    forced(ctx);
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    const int hp = ctx.seerRobot[kFoe].elfPets[slot].hp();
    submit(game,kFoe,Action::ChoosePet,slot);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == slot && pet(ctx,kFoe).hp() == hp && cursor(ctx) == rng,
          "actual replacement enters without reusing the prior execution draw or sustaining a second defeat");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kFoe && e.switch_cause == int(SwitchCause::DEATH);
    }),1,"actual replacement cause is defeat in the real FSM");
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
    Source mother(fixture(),kPass), direct(fixture(),kPass), fail(fixture(),kFail), miss(fixture(),kMiss), normal(fixture(true),kPass);
    const auto first = opening(mother,false,true);
    CHECK(first == opening(direct,false,true),"real same-seed normal red and force-zero reproduce the actual defeat decision");
    const auto ordinary = opening(normal,true,false);
    const auto failed = opening(fail,false,false), missed = opening(miss,false,false);
    CHECK(first.accuracy == ordinary.accuracy && first.variance == ordinary.variance && ordinary.roll == -1 &&
              first.post_red_hp > 0 && failed.roll >= 15 && missed.red == 0 && missed.roll == -1,
          "genuine miss, surviving failed sample and ordinary fatal red do not fabricate a force-zero event");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original forced decisions and complete tape agree");
    auto fork = copy_defeat(mother);
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),0,"36 clone retains the actual force-zero after nonlethal red");
    forced(replay);
    bridges(replay,root.roundCount,true);
    parked.matches(replay,"actual force-zero, original red, finite PP, timing buckets, RNG and tape survive admission");
    auto sibling = copy_defeat(mother);
    const auto& other = sibling->context();
    replace(*sibling,2);
    replace(*fork,1);
    parked.matches(direct.context(),"different real replacement choices cannot advance independent play");
    replace(direct,1);
    Exact(direct.context()).matches(replay,"actual matching forced replacements with identical entry states");
    const Exact alternate(other);
    for (int r=0; r<2; ++r) {
        const auto impact = [](auto& game) {
            const auto& ctx = game.context();
            const int hp = pet(ctx,kFoe).hp();
            const auto draws = ctx.rng().draw_count();
            submit(game,kOwner,Action::SelectSkill,1);
            submit(game,kFoe,Action::Skip);
            fresh_decision(ctx);
            CHECK(pet(ctx,kFoe).hp() < hp && pet(ctx,kFoe).hp() > 0 && ctx.rng().draw_count() == draws+1,
                  "later real ordinary hits do not rerun the old chance execution");
        };
        const Exact before(direct.context());
        impact(*fork);
        before.matches(direct.context(),"the cloned replacement battle does not advance direct play");
        impact(direct);
        Exact(direct.context()).matches(replay,"matching ongoing HP, PP, abilities, raw timers, buckets, RNG and tape");
        parked.matches(root,"later actual play cannot change the source defeat decision");
        alternate.matches(other,"later actual play cannot change the separate replacement");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
