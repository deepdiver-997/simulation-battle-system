// Native 35389 and 36777 share the original per-side typed ramp and cap.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1206, kKey = 990120600, kFull = 35389, kSolo = 36777, kBoost = 20065, kBasic = 10037;
constexpr int kMax = 7200, kAlternate = 6200;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kFull,kSolo,kBasic,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"actual original per-side percentage ramp caster",bar,215,220,kMax);
    const auto reserve = scenario::make_pet(1,"genuine different maximum ramp recipient",bar,215,220,kAlternate);
    const auto foe = scenario::make_pet(2,"actual opponent accuracy donor",{kBoost,kBasic,kBasic,kBasic,kBasic},155,180,18800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void setup(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,4,{5,100,1});
    CHECK(move.id == kBoost && move.must_hit && move.maxPP > 0,"real previous Accuracy gain uses original complete finite skill");
    const int pp = move.pp;
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && ctx.ability_levels[kFoe][5] == 1 && !battle_int_slot(ctx,kKey) && cursor(ctx) == rng,
          "genuine real opposing boost occurs before original untouched ramp state");
}

struct Hit { int ticket,red,pink; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,int percent,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(move.id == kFull && move.type == SkillType::Physical && move.power == 85 && move.accuracy == 97 && !move.must_hit &&
                  move.priority == 3 && move.maxPP == 20 && hit.size() == 2 && hit[0].effect.id == 1207 && hit[1].effect.id == kEffect &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,1,2}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,20,10,40}) &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),
              "complete real co-carrier keeps original typed transfer priority and independent growing percentage in exact order");
    } else if (slot == 1) {
        check_native(move,kEffect,{20,10,40});
        CHECK(move.id == kSolo && move.type == SkillType::Physical && move.power == 130 && move.accuracy == 95 && !move.must_hit &&
                  move.priority == 0 && move.maxPP == 10,"real separate carrier retains original hit and finite PP");
    } else CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"true different ordinary skill does not advance original per-side ramp");
    const int old_count = battle_int_slot(ctx,kKey).value_or(0), hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const int max = pet(ctx,kOwner).numericalBase[NumericalPropertyIndex::HP];
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    const int ticket = move.must_hit ? -1 : rng.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"real natural hit ticket controls the original counter");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner], pink = hp-pet(ctx,kFoe).hp()-red;
    const bool increments = slot < 2 && !miss;
    CHECK_EQ(pink,max*percent/100,"1206 original typed ramp produces its exact real growing percentage debit");
    CHECK(pp-move.pp == 1 && (red > 0) == !miss &&
              battle_int_slot(ctx,kKey).value_or(0) == old_count+int(increments) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "actual native increasing capped percent depends on old typed count, advances only original landed uses and uses actual current caster max");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::PERCENT_VALUE) && e.amount == pink;
    }),int(pink > 0),"genuine actual growing percentage damage has its exact separate event");
    return {ticket,red,pink};
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round,label << ": actual raw timers agree");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), miss(fixture(),14u);
    for (auto* g : {&mother,&direct,&miss}) setup(*g);
    const auto start = cast(mother,0,20), ref = cast(direct,0,20), missed = cast(miss,0,0,true);
    CHECK(start == ref && start.pink == kMax/5 && missed.ticket == 98 && !battle_int_slot(miss.context(),kKey) && miss.context().ability_levels[kFoe][5] == 1,
          "real first original use creates typed ramp only on hit, while true miss does not transfer or initialize it");
    const auto& root = mother.context();
    CHECK(root.ability_levels[kOwner][5] == 2 && root.ability_levels[kFoe][5] == 0 && battle_int_slot(root,kKey) == 1,
          "actual independent original 1207 transfers and doubles true Accuracy, and real 1206 keeps separate typed storage");
    const Exact parked(root);
    parked.matches(direct.context(),"independent native initial ramp and true positive transfer reproduce exact decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(battle_int_slot(replay,kKey).value_or(-1),1,"1206 clone retains the genuine per-side typed first-use increment");
    parked.matches(replay,"actual independent 1207 outcome and per-side native statless ramp survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][5] == 0 && battle_int_slot(other,kKey) == 1 && cursor(other) == cursor(root),
          "real different caster clears transferred Accuracy but retains independent original per-side typed ramp");
    const auto distinct = cast(*sibling,1,30);
    CHECK_EQ(distinct.pink,kAlternate*30/100,"actual new owner uses its smaller maximum with unchanged native per-side count");
    const Exact alternate(other);
    for (int i=0; i<4; ++i) {
        const int slot = i == 3 ? 2 : 1;
        const int pct = i == 0 ? 30 : i == 3 ? 0 : 40;
        const Exact before(direct.context());
        const auto actual = cast(*fork,slot,pct);
        if (i == 0) CHECK(actual.ticket == distinct.ticket && actual.pink > distinct.pink,"same true roll on another genuine source distinguishes max-based actual pink");
        before.matches(direct.context(),"advancing actual original counter cannot alter independent native continuation");
        CHECK(actual == cast(direct,slot,pct),"two cap hits and true alternate ordinary hit match independent sequence and HP");
        Exact(direct.context()).matches(replay,"same actual HP, levels, terminal PP, storage, raw timers, buckets, dice and tape");
        parked.matches(root,"origin original typed counter and prior real damage remain unchanged");
        alternate.matches(other,"true different caster and same side counter advanced in independent branch only");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
