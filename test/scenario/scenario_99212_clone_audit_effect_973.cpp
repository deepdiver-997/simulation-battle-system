// Real 30986 [973:50,22]. Only a genuine round break declares the original
// 50-percent roll; a successful roll produces real Incinerate and derivation.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 30986, kWindow = 28469, kBasic = 10037;
constexpr int kIncinerate = int(AbnormalStatusId::Incinerate), kBurn = int(AbnormalStatusId::Burn);

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"audit caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,160,5500);
    const auto foe = scenario::make_pet(2,"audit target",{kWindow,kBasic,kBasic,kBasic,kBasic},100,140,6500);
    const auto reserve = scenario::make_pet(3,"audit reserve",{kWindow,kBasic,kBasic,kBasic,kBasic},100,140,6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int timer(const BattleContext& ctx,int anomaly) { return ctx.get_abnormal_status_end_round(kFoe,anomaly); }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual choices advance a legal decision");
}

bool window(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT,kFoe),[&](const auto& p) {
        const auto& n = p.second;
        return n.source_id_ == 843 && !n.isExpired(ctx.roundCount) && n.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

unsigned seed_for(bool success) {
    for (unsigned seed = 1234; seed < 1300; ++seed) {
        SbsRng natural(seed);
        if (natural.next() % 100 >= 95) continue; // Match genuine 28469 setup, not a forced hit.
        natural.next(); // Original 100%-accuracy roll is still sampled.
        if ((natural.next() % 100 < 50) == success) return seed;
    }
    CHECK(false,"a natural witness seed exists for each branch");
    return 0;
}

struct Outcome { int raw_end,red,roll; bool operator==(const Outcome&) const = default; };

Outcome cast(Source& game,bool breaks,bool success) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    check_native(move,973,{50,kIncinerate});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 85 && move.accuracy == 100 &&
              !move.must_hit && move.priority == 3 && move.maxPP == 20 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),
          "entire original 30986 retains its original 100% roll, +3, zero crit and finite PP");
    const auto& setup = pet(ctx,kFoe).skills[0];
    SbsRng setup_rng(ctx.rng());
    check_native(setup,843,{4,2});
    CHECK(setup.id == kWindow && !setup.must_hit && setup.accuracy == 95 && setup.effectBranches().size() == 1,
          "real 28469 carries only its plain haste window, with no anomaly immunity coeffect");
    if (breaks) {
        const int setup_accuracy = setup_rng.next() % 100;
        CHECK(setup_accuracy < setup.accuracy,"real setup naturally hits without bypassing the original 95% gate");
    }
    turn(game,Action::Skip,0,breaks ? Action::SelectSkill : Action::Skip);
    CHECK(window(ctx) == breaks && cursor(ctx) == std::pair(setup_rng.state(),setup_rng.draw_count()) && timer(ctx,kIncinerate) == 0,
          "only genuine 28469 creates a removable window, spending its original accuracy draw");
    SbsRng witness(ctx.rng());
    int accuracy = witness.next()%100;
    const int roll = breaks ? witness.next()%100 : -1;
    const int variance = 217 + witness.next()%39;
    CHECK(accuracy < move.accuracy && success == (breaks && roll < 50),"natural two-way chance result is determined without forcing the engine");
    const int round = ctx.roundCount, epoch = ctx.round_effect_valid_id[kFoe], hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,0,Action::Skip);
    const int red = hp-pet(ctx,kFoe).hp(), end = timer(ctx,kIncinerate);
    CHECK(move.pp == pp-1 && red > 0 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "the normal landed hit spends PP; only an actual break adds one real sampled gate before red variance");
    CHECK_EQ(ctx.round_effect_valid_id[kFoe],epoch+int(breaks),"genuine break invalidates the opponent epoch");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    }),int(breaks),"genuine removal event identifies the break lane");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kIncinerate;
    }),int(success),"genuine status event only after natural success");
    CHECK(end == (success ? round+2 : 0) && ctx.has_active_abnormal_status(kFoe,kIncinerate) == success,
          "only the authentic successful roll leaves a nondefault active raw timer");
    std::cout << "973: break=" << breaks << " accuracy=" << accuracy << " roll=" << roll << " variance=" << variance << " red=" << red << " end=" << end << std::endl;
    return {end,red,roll};
}

void probe(auto& game,bool blocked) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[1];
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    CHECK(move.id == kBasic && move.must_hit,"authentic opposing attack is eligible if not controlled");
    turn(game,Action::Skip,0,Action::SelectSkill,1);
    CHECK(move.pp == pp-int(!blocked) && (blocked ? hp == pet(ctx,kOwner).hp() : hp > pet(ctx,kOwner).hp()),
          "973 cloned active Incinerate blocks the actual attack, HP loss and PP expenditure");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG draw count");
    }
};

void test() {
    const unsigned seed = seed_for(true);
    Source mother(fixture(),seed),direct(fixture(),seed),plain(fixture(),seed),miss_gate(fixture(),seed_for(false));
    const auto opening = cast(mother,true,true);
    CHECK(opening == cast(direct,true,true),"actual independent success reaches identical red and Incinerate timer");
    cast(plain,false,false);
    cast(miss_gate,true,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"real successful independent casts reach the same legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(timer(replay,kIncinerate),opening.raw_end,"original living Incinerate timer is copied before continuation");
    parked.matches(replay,"effect already landed before either branch receives input");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::Skip,0,Action::ChoosePet,1);
    probe(*sibling,false);
    CHECK(other.on_stage[kFoe] == 1 && timer(other,kIncinerate) == 0 && timer(other,kBurn) == 0 && other.ability_levels[kFoe][5] == 0,
          "a real replacement does not inherit the original Incinerate or its natural derivation");
    const Exact alternate(other);
    parked.matches(root,"the alternate actual input leaves the source unaffected");
    parked.matches(replay,"the alternate actual input leaves continuation parked");
    for (bool blocked : {true,false}) {
        const Exact before(direct.context());
        probe(*fork,blocked);
        before.matches(direct.context(),"replay moves leave independent play parked");
        probe(direct,blocked);
        Exact(direct.context()).matches(replay,"exact matching HP, PP, stages, status timers, buckets, RNG and tape through expiry");
        parked.matches(root,"real continuation does not consume the source effect");
        alternate.matches(other,"real continuation does not change the switched target");
    }
    CHECK(timer(replay,kIncinerate) == 0 && timer(replay,kBurn) > replay.roundCount && replay.ability_levels[kFoe][5] == -1,
          "ordinary expiry derives the real Burn and lowered Accuracy instead of dropping the cloned timer silently");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
