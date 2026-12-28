// Full popular 37815 keeps real window-break/heal block and fixed drain.
// Original 553 asleep state requires an actual critical, not nominal setup.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kFull = 37815, kShort = 15308, kCrit = 21960;
constexpr int kWound = 20343, kHeal = 20309, kBasic = 10037, kMax = 7200;
constexpr int kSleep = int(AbnormalStatusId::Sleep), kFear = int(AbnormalStatusId::Fear);

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"real critical status caster",{kFull,kShort,kCrit,kBasic,kBasic},200,220,kMax);
    const auto moves = std::array{kCrit,kWound,kBasic,kHeal,kBasic};
    const auto foe = scenario::make_pet(2,"actual critical status target",moves,150,180,10000);
    const auto reserve = scenario::make_pet(2,"actual healthy status replacement",moves,150,180,10000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int sleep_end(const BattleContext& ctx) { return ctx.get_abnormal_status_end_round(kFoe,kSleep); }

void prepare(Source& game,bool arm) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[2];
    const auto& target = pet(ctx,kFoe).skills[0];
    const auto& wound = pet(ctx,kFoe).skills[1];
    check_native(own,58,{2});
    check_native(target,58,{2});
    check_native(wound,28,{5});
    CHECK(own.id == kCrit && target.id == kCrit && own.must_hit && target.must_hit && wound.id == kWound && !wound.must_hit,
          "the original real critical source and earlier wound never modify production odds");
    const int round = ctx.roundCount, pp = own.pp, foe_pp = target.pp, wound_pp = wound.pp;
    SbsRng witness(ctx.rng());
    witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    submit(game,kOwner,arm ? Action::SelectSkill : Action::Skip,arm ? 2 : 0);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+2 && pp-own.pp == int(arm) && foe_pp-target.pp == 1 && wound_pp-wound.pp == 1 &&
              pet(ctx,kOwner).hp() == kMax-kMax/5 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual prior wound and separately armed true opponent window reach a fresh genuine decision");
}

struct Hit { int red,drained,status; bool operator==(const Hit&) const = default; };

Hit cast(Source& game,int slot,bool forced,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        const auto ids = std::array{797,553,894};
        const auto args = std::array{std::vector{kOwner,kFoe,2},std::vector{kOwner,kFoe,100,kSleep},std::vector{kOwner,kFoe,200}};
        CHECK(hit.size() == ids.size(),"whole genuine popular attack retains all three original native clauses");
        for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                             EffectFactory::is_clone_audited(hit[i].effect),"actual original native effects and ownership remain in exact order");
    } else check_native(move,553,{100,kFear});
    CHECK(move.id == (slot == 0 ? kFull : kShort) && move.type == SkillType::Physical && move.critical_strike_rate == 0 &&
              move.power == (slot == 0 ? 160 : 80) && move.accuracy == 95 && move.must_hit == (slot == 0) &&
              move.priority == (slot == 0 ? 0 : 2) && move.maxPP == (slot == 0 ? 5 : 20) && move.carryEffects.empty(),
          "genuine alternative retains native aim and priority; there is no unrelated forced crit flag in the assets");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), self = pet(ctx,kOwner).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (!move.must_hit) CHECK((witness.next()%100 >= move.accuracy) == miss,"true natural short carrier hit gates proc");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const bool landed = forced && !miss;
    const int kind = slot == 0 ? kSleep : kFear;
    const int red = ctx.ws.raw_attack_damage[kOwner], drain = hp-pet(ctx,kFoe).hp()-red;
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && (red > 0) == !miss && ctx.crit_happened[kOwner] == landed &&
              drain == (slot == 0 ? 400 : 0) && pet(ctx,kOwner).hp()-self == drain && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual native critical differs from ordinary hit but same original raw RNG count; full original low-HP drain really pays and restores 400");
    CHECK(ctx.has_active_abnormal_status(kFoe,kind) == landed && (!landed || ctx.get_abnormal_status_end_round(kFoe,kind) == round+2),
          "true critical produces a real original two-round status, never a natural miss or no critical");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kind;
    }),int(landed),"actual original native anomaly is independently visible in genuine status events");
    if (slot == 0) CHECK(ctx.is_immune(kFoe,ImmunityType::HEAL_BLOCK,State::BATTLE_FIRST_SKILL_EFFECT) &&
                             count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_BREAK && e.target == kFoe; }) == 1,
                         "original 797 really breaks the actual prior opponent window and creates the companion heal-block ticket");
    std::cout << "553: critical=" << landed << " red=" << red << " drained=" << drain << " status=" << (landed ? kind : -1) << std::endl;
    return {red,drain,landed ? kind : -1};
}

int reply(auto& game,bool blocked) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[2];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty() && ctx.has_active_abnormal_status(kFoe,kSleep) == blocked,
          "true sleep-gated rival uses original plain real attack without another effect");
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp, round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    if (!blocked) witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,2);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kOwner).hp();
    CHECK(ctx.roundCount == round+1 && pp-move.pp == int(!blocked) && (red > 0) == !blocked &&
              red == ctx.ws.raw_attack_damage[kFoe] && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual original newly applied Sleep withholds true attack and PP; genuine expiry restores the attack and RNG");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), plain(fixture(),1234u), fear(fixture(),1234u), missed(fixture(),2u);
    for (auto* g : {&mother,&direct,&fear,&missed}) prepare(*g,true);
    prepare(plain,false);
    const auto first = cast(mother,0,true), ref = cast(direct,0,true), normal = cast(plain,0,false);
    const auto other_kind = cast(fear,1,true), miss = cast(missed,1,true,true);
    CHECK(first == ref && first.red > normal.red && first.drained == normal.drained && other_kind.status == kFear && miss.red == 0,
          "actual own critical is distinct from real noncritical hit, alternate native status, and genuine unforced miss");
    const auto& root = mother.context();
    const int end = sleep_end(root);
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual popular critical reproduces native sleep, drain and original break");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(sleep_end(replay),end,"553 clone preserves the actual native critical Sleep deadline");
    parked.matches(replay,"actual raw Sleep, HP, preserved native companions and original RNG survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::Skip);
    submit(*sibling,kFoe,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && !other.has_active_abnormal_status(kFoe,kSleep) && cursor(other) == cursor(root),
          "actual different awake replacement removes Sleep and keeps original prior target HP intact");
    CHECK(reply(*sibling,false) > 0,"true separate awake replacement uses its own finite PP and hits normally");
    const Exact alternate(other);
    for (bool blocked : {true,false}) {
        const Exact before(direct.context());
        const int actual = reply(*fork,blocked);
        before.matches(direct.context(),"actual copied status cannot advance independent play");
        const int expected = reply(direct,blocked);
        CHECK_EQ(actual,expected,"actual status block and true expiry match original natural continuation");
        Exact(direct.context()).matches(replay,"actual HP, PP, levels, raw timers, timing buckets, RNG and complete tape match");
        parked.matches(root,"real copied block and expiry preserve original source history");
        alternate.matches(other,"genuinely different awake replacement branch stays parked");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
