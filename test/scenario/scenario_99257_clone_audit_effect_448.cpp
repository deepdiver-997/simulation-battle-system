// True 28532 applies six distinct recurring drops, and 16781 applies only
// Defense and Speed. Round-start resolves after a real active-slot change.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kAll = 28532, kPair = 16781, kGrowl = 20002, kWard = 27932, kBasic = 10037;
constexpr int kRounds = 4, kMax = 6700;
constexpr State kTiming = State::BATTLE_ROUND_START;
using Grades = std::array<int,6>;
constexpr Grades kClear{}, kAllDrop{-1,-1,-1,-1,-1,-1}, kPairDrop{0,-1,0,0,-1,0};

std::array<SeerRobot,2> fixture() {
    const auto caster = std::array{kAll,kPair,kGrowl,kBasic,kBasic};
    const auto target = std::array{kBasic,kWard,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"round-start caster",caster,200,220,kMax);
    const auto own_reserve = scenario::make_pet(2,"caster reserve",caster,190,200,kMax);
    const auto foe = scenario::make_pet(3,"round-start target",target,140,180,kMax);
    const auto foe_reserve = scenario::make_pet(4,"target reserve",target,130,180,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,own_reserve,empty,empty,empty,empty}),SeerRobot({foe,foe_reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

Grades grades(const BattleContext& ctx) {
    Grades result{};
    std::copy_n(ctx.ability_levels[kFoe],result.size(),result.begin());
    return result;
}

Grades multiply(Grades values,int times) {
    for (int& value : values) value *= times;
    return values;
}

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual decisions advance exactly one round");
}

const ContinuousEffect* live(const BattleContext& ctx) {
    for (const auto& [key,n] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (n.source_id_ == 448 && n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount)) return &n;
    }
    return nullptr;
}

void shape(const BattleContext& ctx,int cast_round,int rounds,Grades deltas,int slot) {
    const auto* n = live(ctx);
    CHECK(n && n->getRegisteredRound() == cast_round && n->getDurationRounds() == rounds && n->owner() == kOwner &&
              n->getTriggerState() == kTiming && n->scope_ == EffectScope::ON_STAGE && !n->once_,"actual original caster-owned round-start timing, epoch and duration are intact");
    const auto& cast = pet(ctx,kOwner).skills[slot].effectBranches().at(SkillExecResult::HIT).front().effect;
    auto args = std::vector{kOwner,kFoe};
    args.insert(args.end(),deltas.begin(),deltas.end());
    const auto& e = *n->getEffect();
    CHECK((e.id == 448 && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == args &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{8} && !e.args.extra),
          "genuine six-slot payload remains self-owned under the real native function identity");
}

int cast(Source& game,int slot,bool ward=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) check_native(move,448,{4,-1,-1,-1,-1,-1,-1});
    else check_native(move,448,{3,0,-1,0,0,-1,0});
    CHECK(move.id == (slot == 0 ? kAll : kPair) && move.type == (slot == 0 ? SkillType::Attribute : SkillType::Physical) &&
              move.power == (slot == 0 ? 0 : 70) && move.must_hit == (slot == 0) && move.accuracy == (slot == 0 ? 95 : 100) &&
              move.priority == (slot == 0 ? 0 : 2) && move.maxPP == 20 && move.carryEffects.empty(),"original carriers keep full six-slot parameters, finite PP, hit and priority");
    if (ward) check_native(pet(ctx,kFoe).skills[1],710,{4});
    const int hp = pet(ctx,kFoe).hp(), round = ctx.roundCount, pp = move.pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,slot,ward ? Action::SelectSkill : Action::Skip,ward ? 1 : 0);
    const int red = slot == 1 ? ctx.ws.raw_attack_damage[kOwner] : 0;
    CHECK(move.pp == pp-1 && hp-pet(ctx,kFoe).hp() == red && (slot == 0 || red > 0) && grades(ctx) == kClear &&
              ctx.rng().draw_count() == draws+2*slot,"real cast spends finite PP and has no immediate 448 stage movement or extra RNG");
    shape(ctx,round,slot == 0 ? 4 : 3,slot == 0 ? kAllDrop : kPairDrop,slot);
    return round;
}

int tick(auto& game,Grades expected,bool foe_attack=false,bool foe_swap=false,bool own_swap=false) {
    const auto& ctx = game.context();
    const int owner_epoch = ctx.round_effect_valid_id[kOwner], foe_epoch = ctx.round_effect_valid_id[kFoe];
    const auto previous = foe_swap ? kClear : grades(ctx);
    const int round = ctx.roundCount, hp = pet(ctx,kOwner).hp(), pp = pet(ctx,kFoe).skills[0].pp;
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    turn(game,own_swap ? Action::ChoosePet : Action::Skip,int(own_swap),
         foe_swap ? Action::ChoosePet : foe_attack ? Action::SelectSkill : Action::Skip,int(foe_swap));
    CHECK(grades(ctx) == expected,"448 copied live round-start node applies the original actual ability declines");
    const int red = foe_attack ? ctx.ws.raw_attack_damage[kFoe] : 0;
    if (!own_swap) CHECK(hp-pet(ctx,kOwner).hp() == red,"actual opposing red lands independently of the original round-start stage movement");
    CHECK(pet(ctx,kFoe).skills[0].pp == pp-int(foe_attack) && ctx.rng().draw_count() == draws+int(foe_attack) &&
              (!foe_attack || red > 0),"real attack uses original finite PP and its one red variance, whereas skips and switches do not");
    if (foe_swap) CHECK(ctx.on_stage[kFoe] == 1 && ctx.round_effect_valid_id[kFoe] != foe_epoch &&
                            ctx.round_effect_valid_id[kOwner] == owner_epoch && live(ctx),"true target swap resets prior grades but does not cancel the caster window");
    if (own_swap) CHECK(ctx.on_stage[kOwner] == 1 && ctx.round_effect_valid_id[kOwner] != owner_epoch && !live(ctx),"true caster swap cancels its window before any tick");
    std::vector<std::array<int,3>> actual, changes;
    for (std::size_t i=from; i<ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        if (sample.state != int(kTiming)) continue;
        for (const auto& e : sample.events) {
            if (e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe) actual.push_back({e.stat_index,e.level_after,e.level_delta});
        }
    }
    for (int i=0; i<6; ++i) if (expected[i] != previous[i]) changes.push_back({i,expected[i],expected[i]-previous[i]});
    CHECK(actual == changes,"actual selected stage deltas land at original round-start with exact signs and target");
    std::cout << "448: round=" << round << " target slot=" << ctx.on_stage[kFoe] << " ATK=" << expected[0]
              << " DEF=" << expected[1] << " Speed=" << expected[4] << " incoming red=" << red << std::endl;
    return red;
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), ward(fixture(),1234u), pair(fixture(),1234u);
    const int original = cast(mother,0);
    CHECK_EQ(cast(direct,0),original,"two actual original casts in the same round");
    tick(mother,kAllDrop);
    tick(direct,kAllDrop);
    check_native(pet(ward.context(),kOwner).skills[2],5,{0,100,-1});
    turn(ward,Action::SelectSkill,2);
    CHECK_EQ(grades(ward.context())[0],-1,"real Growl makes actual weakness needed for the opposing 710 cleanse and ward");
    cast(ward,0,true);
    CHECK(ward.context().is_immune(kFoe,ImmunityType::STAT_DROP,kTiming),"the opposing real 710 immunity is active at round-start");
    tick(ward,kClear);
    cast(pair,1);
    tick(pair,kPairDrop);
    tick(pair,multiply(kPairDrop,2));
    tick(pair,multiply(kPairDrop,2));

    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent genuine first tick reaches the same non-default levels and live decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,original,kRounds,kAllDrop,0);
    parked.matches(replay,"actual typed ability levels and original live window survive admission");
    auto target_branch = mother.clone();
    const auto& other = target_branch->context();
    tick(*target_branch,kAllDrop,false,true);
    const auto different_red = tick(*target_branch,multiply(kAllDrop,2),true);
    const Exact alternate(other);
    auto caster_branch = mother.clone();
    const auto& changed = caster_branch->context();
    tick(*caster_branch,kAllDrop,false,false,true);
    const Exact cancelled(changed);

    for (int n : {2,3,3}) {
        const Exact before(direct.context());
        const auto red = tick(*fork,multiply(kAllDrop,n),true);
        if (replay.roundCount == 3) CHECK(red == different_red && cursor(replay) == cursor(other),"genuine switched target reaches the same reduction a round later on the same variance");
        if (replay.roundCount >= kRounds) CHECK(!live(replay),"original exclusive four-round lifecycle expires without erasing prior real levels");
        before.matches(direct.context(),"clone cannot advance independent original round-start decision");
        CHECK_EQ(tick(direct,multiply(kAllDrop,n),true),red,"straight actual red observes the exact same effective Attack stage");
        Exact(direct.context()).matches(replay,"real rounds match HP, finite PP, levels, raw timers, timing buckets, RNG and tape");
        parked.matches(root,"real repeated ticks cannot alter the source decision");
        alternate.matches(other,"genuine target replacement continues on its own branch");
        cancelled.matches(changed,"genuine caster replacement stays independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
