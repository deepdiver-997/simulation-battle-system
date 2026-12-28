// Original popular 19861 breaks an actual future critical window and submits native Burn.
// Its zero duration argument retains the original anomaly primitive's default duration.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 901, kPopular = 19861, kRisk = 32413, kCrit = 20355, kBasic = 10037;
constexpr int kBurn = int(AbnormalStatusId::Burn), kTargetHp = 8000;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"actual round break caster",{kPopular,kRisk,kBasic,kBasic,kBasic},210,200,6500);
    const auto bar = std::array{kCrit,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"actual positive critical window target",bar,150,180,kTargetHp);
    const auto fresh = scenario::make_pet(2,"actual clean reserve target",bar,150,180,kTargetHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,fresh,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void arm(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,58,{2});
    CHECK(move.id == kCrit && move.must_hit && move.maxPP == 10 && move.type == SkillType::Attribute,"actual upcoming critical source is the genuine complete finite native move");
    const auto rng = cursor(ctx);
    const int pp = move.pp;
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && ctx.has_round_effects(kFoe) && cursor(ctx) == rng,"genuine selected opponent turn creates original live future critical node");
}

int cast(auto& game,int slot,bool breaking,bool miss=false,bool swap=false,bool prior_burn=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) check_native(move,kEffect,{2,0,0,0,0,0});
    else check_native(move,kEffect,{2,0,0,0,2,0});
    CHECK(move.id == (slot == 0 ? kPopular : kRisk) && move.type == SkillType::Physical && !move.must_hit &&
              move.priority == (slot == 0 ? 3 : 0) && move.maxPP == (slot == 0 ? 20 : 5) &&
              move.accuracy == (slot == 0 ? 100 : 95) && move.power == (slot == 0 ? 85 : 150),
          "genuine carriers retain unapplied leaf argument values, hit flags, priority and PP");
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const int target_hp = target.hp(), old_hp = old.hp(), pp = move.pp, round = ctx.roundCount, epoch = ctx.round_effect_valid_id[kFoe];
    CHECK(!breaking || (ctx.has_round_effects(kFoe) && !swap),"positive control starts at an original real opponent window");
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    CHECK((rng.next()%100 >= move.accuracy) == miss,"genuine normal hit or miss controlled by the real ticket");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    const int periodic = breaking || prior_burn ? kTargetHp/8 : 0;
    CHECK((red > 0) == !miss && pp-move.pp == 1 && target_hp-target.hp() == red+periodic && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "native hit, PP, actual red and separate Burn cycle retain independent HP and RNG accounts");
    if (breaking) CHECK(!ctx.has_round_effects(kFoe) && ctx.round_effect_valid_id[kFoe] != epoch &&
                            ctx.get_abnormal_status_end_round(kFoe,kBurn) == round+2 && ctx.has_active_abnormal_status(kFoe,kBurn),
                        "real successful original break advances epoch and applies true Burn at default duration");
    if (miss) CHECK(ctx.has_round_effects(kFoe) && ctx.round_effect_valid_id[kFoe] == epoch,"actual natural miss cannot clear any genuine original node");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp && !ctx.has_active_abnormal_status(kFoe,kBurn),
                    "actual clean replacement takes red without a break, without retroactively touching original target HP");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe; }),
             int(breaking),"only successful native break emits the genuine break event");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kBurn;
    }),int(breaking),"only actual original break applies a new Burn; its old periodic damage is independent");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kFoe && e.damage_kind == int(DamageKind::TRUE_DMG) && e.amount == periodic;
    }),int(periodic > 0),"native Burn cycle has actual holder-attributed true damage");
    return red;
}

void reply(auto& game,bool critical) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[1];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.critical_strike_rate == 0,"true ordinary critical witness has no built-in critical chance");
    const int self = pet(ctx,kOwner).hp(), pp = move.pp;
    SbsRng rng(ctx.rng());
    rng.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    CHECK(ctx.crit_happened[kFoe] == critical && pp-move.pp == 1 && self-pet(ctx,kOwner).hp() > 0 &&
              self-pet(ctx,kOwner).hp() == ctx.ws.raw_attack_damage[kFoe] && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "actual recipient physical reply proves copied original break removed the real forced critical window");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and exact RNG match");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), miss(fixture(),14u), empty(fixture(),1234u);
    for (auto* g : {&mother,&direct,&miss}) arm(*g);
    const int original = cast(mother,0,true), baseline = cast(direct,0,true);
    CHECK_EQ(original,baseline,"same genuine opening break results are independently reproducible");
    cast(miss,1,false,true);
    reply(miss,true);
    cast(empty,0,false);
    const auto& root = mother.context();
    const int until = root.get_abnormal_status_end_round(kFoe,kBurn);
    const Exact parked(root);
    parked.matches(direct.context(),"independent genuine broken epoch and resulting raw Burn match");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.get_abnormal_status_end_round(kFoe,kBurn),until,"901 clone retains the actual default Burn timer from the successful break");
    parked.matches(replay,"native broken critical window and actual Burn survive cloning together");
    auto sibling = mother.clone();
    const auto& alternative = sibling->context();
    CHECK(cast(*sibling,0,false,false,true) > 0,"native genuine replacement lets real red land without inheriting old Burn");
    const Exact different(alternative);
    const int a = cast(*fork,0,false,false,false,true), b = cast(direct,0,false,false,false,true);
    CHECK_EQ(a,b,"second attack independently matches original still-active Burn, rather than reapplying after no break");
    Exact(direct.context()).matches(replay,"real game contexts match after original Burn ticks and expires");
    reply(*fork,false);
    reply(direct,false);
    Exact(direct.context()).matches(replay,"actual reply, exact timers, HP, finite PP, stage slots, buckets, RNG and full tape match");
    parked.matches(root,"advancing the actual branch does not change original decision");
    different.matches(alternative,"actual replacement branch remains independent");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
