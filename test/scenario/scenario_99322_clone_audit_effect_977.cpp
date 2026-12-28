// Genuine full 28609 breaks a real round window, clears real boosts and drains twice only below half HP.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 977, kFull = 28609, kBasic = 10037;
constexpr int kBoost = 20010, kWindow = 20355, kHalf = 28849, kFifth = 20343, kHeal = 20309;
constexpr int kMax = 7200, kFoeHp = 12000, kReplacement = 9900;

std::array<SeerRobot,2> fixture() {
    const auto caster = scenario::make_pet(1,"actual low HP native drain caster",{kFull,kBasic,kBasic,kBasic,kBasic},215,220,kMax);
    const auto bar = std::array{kBoost,kWindow,kHalf,kFifth,kHeal};
    const auto foe = scenario::make_pet(2,"actual round effect and positive stage source",bar,155,180,kFoeHp);
    const auto alt = scenario::make_pet(2,"actual alternate maximum HP target",bar,155,180,kReplacement);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,empty,empty,empty,empty,empty}),SeerRobot({foe,alt,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void native(auto& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    if (slot == 0) check_native(move,4,{0,100,2});
    if (slot == 1) check_native(move,58,{2});
    if (slot == 2) check_native(move,28,{2});
    if (slot == 3) check_native(move,28,{5});
    if (slot == 4) check_native(move,43,{3});
    const auto ids = std::array{kBoost,kWindow,kHalf,kFifth,kHeal};
    CHECK(move.id == ids[slot],"original complete genuine setup or recovery uses real SQLite id");
    const int self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp;
    SbsRng rng(ctx.rng());
    if (!move.must_hit) CHECK(rng.next()%100 < move.accuracy,"genuine natural support accuracy lands without forced ticket");
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    const int damage = slot == 2 ? kMax/2 : slot == 3 ? kMax/5 : 0;
    CHECK(pp-move.pp == 1 && self-pet(ctx,kOwner).hp() == damage && pet(ctx,kFoe).hp()-target == (slot == 4 ? kFoeHp/3 : 0) &&
              cursor(ctx) == std::pair(rng.state(),rng.draw_count()),"original independent setup action spends real PP and applies exact wound or recovery");
}

struct Hit { int fixed,heal; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& branch = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(branch.size() == 3 && branch[0].effect.id == 180 && branch[1].effect.id == 33 && branch[2].effect.id == kEffect &&
              branch[0].effect.args.owned_int_args == std::vector({kOwner,kFoe}) && branch[1].effect.args.owned_int_args == std::vector({kOwner,kFoe}) &&
              branch[2].effect.args.owned_int_args == std::vector({kOwner,kFoe,3,2}) && EffectFactory::is_clone_audited(branch[0].effect) &&
              EffectFactory::is_clone_audited(branch[1].effect) && EffectFactory::is_clone_audited(branch[2].effect),"complete genuine carrier retains its true original break, clear and low-HP drain order");
    CHECK(move.id == kFull && move.must_hit && move.accuracy == 95 && move.maxPP == 10 && move.priority == 0 && move.type == SkillType::Attribute,
          "genuine original Attribute finite PP and native hit flags remain intact");
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const int self = pet(ctx,kOwner).hp(), hp = target.hp(), old_hp = old.hp(), pp = move.pp;
    const int amount = (swap ? kReplacement : kFoeHp)/3, repeats = self < kMax/2 ? 2 : 1;
    const bool breaks = !swap && ctx.has_round_effects(kFoe), clears = !swap && ctx.ability_levels[kFoe][0] > 0;
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int fixed = hp-target.hp(), heal = pet(ctx,kOwner).hp()-self;
    CHECK(fixed == repeats*amount && heal == std::min(kMax-self,fixed) && pp-move.pp == 1 && cursor(ctx) == rng &&
              ctx.ws.raw_attack_damage[kOwner] == 0,"strict pre-heal low-HP threshold governs one or two actual native fixed debits and capped recovery");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == amount;
    }),repeats,"original repeated fixed events have the exact native size, number, actor and target");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_BREAK && e.target == kFoe; }),int(breaks),"native round break remains independently emitted");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 0; }),
             int(clears),"actual stat clearance remains independent from the actual two separate debits");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp,"actual replacement uses different target max and leaves old target unmodified");
    return {fixed,heal};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": same raw timers and exact RNG");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), equal(fixture(),1234u);
    for (auto* g : {&mother,&direct}) {
        for (int slot : {0,2,3,1}) native(*g,slot);
        const auto& ctx = g->context();
        CHECK(ctx.ability_levels[kFoe][0] == 2 && ctx.has_round_effects(kFoe) && pet(ctx,kOwner).hp() == 2160,
              "actual prior actions supply two genuine co-carrier conditions and true low health");
    }
    native(equal,2);
    const auto threshold = cast(equal);
    CHECK(threshold.fixed == 4000 && threshold.heal == 3600,"exactly half HP uses original single drain, not double");
    const auto paid = cast(mother), ref = cast(direct);
    CHECK(paid == ref && paid.fixed == 8000 && paid.heal == 5040,"real lower HP doubles native drain even though first recovery alone would cross the threshold");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual double drain and complete real co-carriers reproduce exact decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),4000,"977 clone retains the actual doubled low-HP fixed debit");
    parked.matches(replay,"successful exact clone retains real two debits, healed HP and independent cleared state");
    auto sibling = mother.clone();
    const auto alternative_hit = cast(*sibling,true);
    CHECK(alternative_hit.fixed == 3300 && alternative_hit.heal == 0,"true different replacement uses its own max HP and uncoupled full-health recovery");
    const Exact alternative(sibling->context());
    native(*fork,4);
    native(direct,4);
    Exact(direct.context()).matches(replay,"opponent actual heal separately matches independent continuation");
    const auto follow = cast(*fork), independent = cast(direct);
    CHECK(follow == independent && follow.fixed == 4000 && follow.heal == 0,"real full-health continuation now pays one original drain and no actual heal");
    Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, timing buckets, RNG and complete tape match");
    parked.matches(root,"real separate continuation cannot alter initial native cost, paybacks or copied stages");
    alternative.matches(sibling->context(),"true differently selected reserve remains independent");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
