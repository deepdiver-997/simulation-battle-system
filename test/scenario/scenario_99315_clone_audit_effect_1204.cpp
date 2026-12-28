// Preserve original 1204's round-based meaning of future attacks, including Skip consuming a round.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1204, kTwo = 29027, kOne = 38209, kBasic = 10037;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kTwo,kOne,kBasic,kBasic,kBasic};
    const auto self = scenario::make_pet(1,"actual future-critical caster",bar,210,220,7200);
    const auto foe = scenario::make_pet(2,"ordinary native target",{kBasic,kBasic,kBasic,kBasic,kBasic},150,180,12800);
    const auto reserve = scenario::make_pet(2,"actual alternate target",{kBasic,kBasic,kBasic,kBasic,kBasic},150,180,13100);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({self,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* live(const BattleContext& ctx,int duration) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,item] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (item.source_id_ != kEffect || item.isExpired(ctx.roundCount) || item.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *item.getEffect();
        const auto& branch = pet(ctx,kOwner).skills[duration == 1 ? 1 : 0].effectBranches().at(SkillExecResult::HIT);
        CHECK(!found && item.getRegisteredRound() == 1 && item.getDurationRounds() == duration &&
                  item.scope_ == EffectScope::ON_STAGE && item.owner() == kOwner && !item.once_ && item.getTriggerState() == kTiming &&
                  e.id == kEffect && e.logic == branch.front().effect.logic && EffectFactory::is_clone_audited(e) &&
                  e.args.owned_int_args == std::vector({kOwner,kFoe}) && e.args.owned_vec_offsets == std::vector({0}) &&
                  e.args.owned_vec_sizes == std::vector({2}),"authentic future bridge retains original epoch, extent, owner and exact payload");
        found = &item;
    }
    return found;
}

void open(Source& game,bool one,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[int(one)];
    const int duration = one ? 1 : 2;
    check_native(move,kEffect,{duration});
    CHECK(move.id == (one ? kOne : kTwo) && move.priority == 0 && move.accuracy == 95 && !move.must_hit &&
              move.maxPP == (one ? 20 : 10) && move.power == (one ? 100 : 0) && move.critical_strike_rate == 0 &&
              move.type == (one ? SkillType::Physical : SkillType::Attribute),"authentic one and two carriers retain true PP, accuracy and execution type");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    SbsRng rng(ctx.rng());
    const int ticket = rng.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"real original opening naturally hits or misses");
    if (one && !miss) rng.next();
    submit(game,kOwner,Action::SelectSkill,int(one));
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == 1 && pp-move.pp == 1 && !ctx.crit_happened[kOwner] && !ctx.ws.must_crit[kOwner] &&
              (hp-pet(ctx,kFoe).hp() > 0) == (one && !miss) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()) &&
              bool(live(ctx,duration)) == !miss,"original successful use or natural miss arms only its true unchanged future duration");
}

int strike(auto& game,bool crit,bool use=true,bool switch_target=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    const auto& original = pet(ctx,kFoe);
    const auto& target = switch_target ? ctx.seerRobot[kFoe].elfPets[1] : original;
    const int original_hp = original.hp(), hp = target.hp(), pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.critical_strike_rate == 0 && move.effectBranches().empty(),
          "ordinary real follow-up has no independent critical chance");
    SbsRng rng(ctx.rng());
    if (use) rng.next();
    submit(game,kOwner,use ? Action::SelectSkill : Action::Skip,use ? 2 : 0);
    submit(game,kFoe,switch_target ? Action::ChoosePet : Action::Skip,int(switch_target));
    fresh_decision(ctx);
    const int red = hp-target.hp();
    if (use) CHECK(ctx.crit_happened[kOwner] == crit && ctx.ws.must_crit[kOwner] == crit,
                   "1204 copied live bridge gives the original real next attack its guaranteed critical hit");
    else CHECK(!ctx.crit_happened[kOwner] && ctx.ws.must_crit[kOwner] == crit,
               "real Skip still advances the native forced-critical round without an attack");
    CHECK(ctx.roundCount == round+1 && pp-move.pp == int(use) && red == ctx.ws.raw_attack_damage[kOwner] &&
              (red > 0) == use && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "native attack or Skip updates actual PP, red and RNG without a new crit roll");
    if (switch_target) CHECK(ctx.on_stage[kFoe] == 1 && original.hp() == original_hp,"genuine target change leaves original target untouched");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),int(use),"actual original red has one native damage event or none on Skip");
    return red;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and exact RNG remain equal");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), alt_direct(fixture(),1234u), one(fixture(),1234u), missed(fixture(),14u);
    for (auto* s : {&mother,&direct,&alt_direct}) open(*s,false);
    open(one,true);
    strike(one,true);
    strike(one,false);
    open(missed,false,true);
    strike(missed,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real successful two-round cast reaches exact decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(live(replay,2),"both native eligible future rounds materialize as one original bridge");
    parked.matches(replay,"cloned real critical bridge matches the independent cast");
    auto sibling = mother.clone();
    const auto& alternate = sibling->context();
    const int skipped = strike(*sibling,true,false), ref_skipped = strike(alt_direct,true,false);
    CHECK_EQ(skipped,ref_skipped,"real Skip consumes the first originally eligible round");
    const int switched = strike(*sibling,true,true,true), ref_switched = strike(alt_direct,true,true,true);
    CHECK_EQ(switched,ref_switched,"original second native crit can hit true switched target without crossing branches");
    const int ordinary = strike(*sibling,false), ref_ordinary = strike(alt_direct,false);
    CHECK_EQ(ordinary,ref_ordinary,"window does not refund the round skipped in real play");
    const Exact other(alternate);
    other.matches(alt_direct.context(),"different real input choices also match independent replay exactly");
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const int actual = strike(*fork,i<2);
        before.matches(direct.context(),"real advancing clone cannot advance independent carrier");
        const int expected = strike(direct,i<2);
        CHECK_EQ(actual,expected,"both actual native criticals and the expiry hit match independent play");
        Exact(direct.context()).matches(replay,"actual HP, stages, finite PP, timers, buckets, RNG and tape match");
        parked.matches(root,"actual cloned future hits do not change the original decision");
        other.matches(alternate,"real skipped and switched alternate stays independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
