// Real 34776 checks positive self stages and drops a separate enemy Accuracy slot.
// The native 15677 alternate retains its own priority and smaller signed delta.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kAttack = 0, kAim = 5;
constexpr int kPopular = 34776, kFast = 15677, kBoost = 20010, kWard = 20012, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kPopular,kFast,kBoost,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"actual positive-stage caster",bar,220,200,7200);
    const auto fresh = scenario::make_pet(1,"actual unboosted replacement",bar,220,200,7200);
    const auto foe = scenario::make_pet(2,"actual opponent with original stat-drop ward",{kWard,kBasic,kBasic,kBasic,kBasic},160,180,10800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,fresh,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void setup(Source& game,bool ward) {
    const auto& ctx = game.context();
    const int owner = ward ? kFoe : kOwner, slot = ward ? 0 : 2;
    const auto& move = pet(ctx,owner).skills[slot];
    if (ward) check_native(move,47,{5});
    else check_native(move,4,{kAttack,100,2});
    CHECK(move.id == (ward ? kWard : kBoost) && move.must_hit && move.maxPP == (ward ? 30 : 15),
          "setup uses native finite real ward or boost with original targeting and no accuracy roll");
    const int pp = move.pp;
    const auto rng = cursor(ctx);
    submit(game,kOwner,ward ? Action::Skip : Action::SelectSkill,ward ? 0 : 2);
    submit(game,kFoe,ward ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && cursor(ctx) == rng,
          "actual nonrandom setup spends its own finite PP only");
    if (ward) CHECK(ctx.is_immune(kFoe,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT),
                     "real previously cast native 47 is an active ward");
    else CHECK_EQ(ctx.ability_levels[kOwner][kAttack],2,"original support creates genuine positive Attack");
}

struct Hit { int ticket,red,drop; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,int expected_drop,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    check_native(move,577,{kAim,slot == 0 ? -2 : -1});
    CHECK(move.id == (slot == 0 ? kPopular : kFast) && move.type == SkillType::Physical && !move.must_hit && move.carryEffects.empty() &&
              move.power == (slot == 0 ? 130 : 80) && move.priority == (slot == 0 ? 0 : 2) &&
              move.accuracy == (slot == 0 ? 95 : 100) && move.maxPP == (slot == 0 ? 10 : 20),
          "both actual attack carriers preserve original accuracy, power, priority and finite PP");
    const auto from = ctx.tape_.samples().size();
    const auto stages = std::to_array(ctx.ability_levels[kFoe]);
    const int pp = move.pp, hp = pet(ctx,kFoe).hp(), round = ctx.roundCount;
    SbsRng rng(ctx.rng());
    const int ticket = rng.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"actual real natural hit ticket controls underlying attack");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp(), drop = stages[kAim]-ctx.ability_levels[kFoe][kAim];
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && (red > 0) == !miss &&
              red == ctx.ws.raw_attack_damage[kOwner] && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "normal native hit, PP, actual red damage and consumed RNG remain unchanged");
    CHECK_EQ(drop,expected_drop,"original signed Accuracy drop observes the actual self-boost gate and target ward");
    for (int i=0; i<BattleContext::kAbilityLevelSlotCount; ++i) {
        if (i != kAim) CHECK_EQ(ctx.ability_levels[kFoe][i],stages[i],"genuine 577 does not change a different enemy stage");
    }
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == kAim && e.level_delta == -expected_drop;
    }),int(expected_drop != 0),"only actual landed stage drops emit the native stat event");
    return {ticket,red,drop};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw status timers and RNG match");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), blocked(fixture(),1234u), missed(fixture(),14u);
    for (auto* game : {&mother,&direct,&blocked,&missed}) setup(*game,false);
    setup(blocked,true);
    CHECK(cast(mother,0,2) == cast(direct,0,2),"real popular carrier drops 2 Accuracy after actual +2 Attack");
    CHECK(cast(blocked,0,0).red > 0,"genuine ward blocks the separate original stage drop but not actual red damage");
    CHECK_EQ(cast(missed,0,0,true).ticket,98,"genuine original natural miss blocks the entire hit branch despite real positive stage");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent native boost and drop match the exact real pre-clone decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kFoe][kAim],-2,"577 clone retains the actual native enemy Accuracy drop");
    parked.matches(replay,"actual positive gate and Accuracy drop survive valid cloning");
    auto sibling = mother.clone();
    const auto& alternative = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(alternative);
    CHECK(alternative.on_stage[kOwner] == 1 && alternative.ability_levels[kOwner][kAttack] == 0 &&
              alternative.ability_levels[kFoe][kAim] == -2 && cursor(alternative) == cursor(root),
          "true owner switch clears positive self input but preserves independent target stage and RNG");
    const auto changed = cast(*sibling,1,0);
    const Exact other(alternative);
    for (int i=0; i<2; ++i) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,1,1);
        if (i == 0) CHECK(actual.ticket == changed.ticket && actual.red > changed.red && actual.drop == 1 && changed.drop == 0,
                          "original speed-altering carrier lands on the same ticket; only real positive caster qualifies for a drop");
        before.matches(direct.context(),"advancing the live gate on one branch cannot advance independent replay");
        CHECK(actual == cast(direct,1,1),"same selected original priority carrier produces identical red and native stage loss");
        Exact(direct.context()).matches(replay,"exact HP, finite PP, levels, raw timers, timing pipes, RNG and complete tape agree");
        parked.matches(root,"original genuine Accuracy drop remains at exact pre-clone state");
        other.matches(alternative,"genuine unboosted replacement stays separate from the repeated boosted attack");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
