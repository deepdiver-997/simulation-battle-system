// Authentic 28748 and 22645 keep their different six-value payloads.
// The existing TEAM watcher reacts to actual EVENT_HIT, including Attributes.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kGuard = 28748, kOther = 22645, kBasic = 10037, kAgility = 20017, kFast = 11043;
constexpr int kDef = int(NumericalPropertyIndex::DEFENSE), kSpDef = int(NumericalPropertyIndex::SPECIAL_DEFENSE);
constexpr int kSpeed = 4, kAccuracy = 5, kRounds = 3;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kGuard,kOther,kBasic,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"hit-drop caster",moves,200,220,6400);
    const auto reserve = scenario::make_pet(2,"hit-drop reserve",moves,190,220,6400);
    const auto foe = scenario::make_pet(3,"hit-drop target",{kBasic,kAgility,kFast,kBasic,kBasic},140,180,7100);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int watch(const BattleContext& ctx,int round) {
    int handle = -1;
    for (const auto& [key,w] : ctx.event_center_.watchers()) {
        if (w.register_round+w.duration_rounds <= ctx.roundCount) continue;
        CHECK(handle < 0 && w.type == EventType::EVENT_HIT && w.owner == kOwner && w.register_round == round &&
                  w.duration_rounds == kRounds && w.scope_ == WatcherScope::TEAM && !w.once && w.clone_copyable &&
                  w.fn && w.source_effect_id == 0,"only the genuine original zero-source TEAM HIT watcher is live and copy audited");
        handle = key;
    }
    return handle;
}

void inspect(const Skills& move,int slot) {
    if (slot == 0) check_native(move,477,{3,0,-2,0,-2,0,0});
    else check_native(move,477,{3,0,0,0,0,-1,-1});
    CHECK(move.id == (slot == 0 ? kGuard : kOther) && move.type == SkillType::Attribute && move.must_hit == (slot == 1) &&
              move.accuracy == (slot == 0 ? 95 : 100) && move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty(),
          "real original carriers preserve semantic arrays, hit behavior and finite PP");
}

void play(auto& game,Action own,int slot,Action foe,int foe_slot,int delta,int shape_slot=0,bool miss=false) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& current = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& chosen = caster.skills[slot];
    const auto& incoming = pet(ctx,kFoe).skills[foe_slot];
    const int hp = current.hp(), prior = caster.hp(), own_pp = chosen.pp, foe_pp = incoming.pp, round = ctx.roundCount;
    const int a = shape_slot == 0 ? kDef : kSpeed, b = shape_slot == 0 ? kSpDef : kAccuracy;
    const int before_a = ctx.ability_levels[kFoe][a], before_b = ctx.ability_levels[kFoe][b];
    const bool hit_by_physical = foe == Action::SelectSkill && foe_slot != 1;
    const bool agility = foe == Action::SelectSkill && foe_slot == 1;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const bool incoming_first = hit_by_physical && foe_slot == 2 && own == Action::SelectSkill;
    if (incoming_first) witness.next();
    if (own == Action::SelectSkill) {
        inspect(chosen,slot);
        if (!chosen.must_hit) CHECK((witness.next()%100 >= chosen.accuracy) == miss,"original natural window cast may miss");
    }
    if (agility) check_native(incoming,4,{kSpeed,100,2});
    if (hit_by_physical) {
        CHECK(incoming.must_hit && incoming.id == (foe_slot == 0 ? kBasic : kFast),"actual opposing finite physical hit has its original guaranteed behavior");
        if (!incoming_first) witness.next();
    }
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][a],std::max(-6,before_a+delta)+int(agility && a == kSpeed)*2,
             "477 copied TEAM HIT watcher applies the exact original mapped target decline");
    CHECK_EQ(ctx.ability_levels[kFoe][b],std::max(-6,before_b+delta),"original second affected slot is separate from the first and the original agility boost");
    const int red = ctx.ws.raw_attack_damage[kFoe];
    CHECK(ctx.roundCount == round+1 && hp-current.hp() == red && (red > 0) == hit_by_physical &&
              chosen.pp == own_pp-int(own == Action::SelectSkill) && incoming.pp == foe_pp-int(foe == Action::SelectSkill) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"true physical red, true Attribute's lack of red, finite PP and natural draw counts stay distinct");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == prior,"actual reserve takes its own incoming damage while the TEAM watch persists");
    std::vector<std::pair<int,int>> changed;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe) changed.push_back({e.stat_index,e.level_delta});
        return false;
    });
    std::vector<std::pair<int,int>> expected;
    if (delta) {
        expected.push_back({a,delta});
        expected.push_back({b,delta});
    }
    if (agility) expected.push_back({kSpeed,2});
    CHECK(changed == expected,"actual EVENT_HIT applies native mapped declines independently of red and of the genuine chosen Attribute's own boost");
    std::cout << "477: round=" << round << " incoming=" << incoming.id << " caster slot=" << ctx.on_stage[kOwner]
              << " red=" << red << " two drops=" << delta << std::endl;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), other_move(fixture(),1234u), late(fixture(),1234u), missed(fixture(),14u);
    play(mother,Action::SelectSkill,0,Action::SelectSkill,0,-2);
    play(direct,Action::SelectSkill,0,Action::SelectSkill,0,-2);
    play(other_move,Action::SelectSkill,1,Action::SelectSkill,0,-1,1);
    play(late,Action::SelectSkill,0,Action::SelectSkill,2,0);
    play(missed,Action::SelectSkill,0,Action::SelectSkill,0,0,0,true);
    CHECK(watch(other_move.context(),0) > 0 && watch(late.context(),0) > 0 && watch(missed.context(),0) < 0,
          "real different carrier and actual post-hit arming contrast with original natural miss");
    play(late,Action::Skip,0,Action::SelectSkill,0,-2);
    const auto& root = mother.context();
    const Exact parked(root);
    const int handle = watch(root,0);
    CHECK(handle > 0 && watch(direct.context(),0) == handle,"the independent actual TEAM watcher handle and original drops agree");
    parked.matches(direct.context(),"same real hit and native mapped Defense/Sp.Defense drops reach matching decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(watch(replay,0),handle,"clone retains the exact admitted original mapped TEAM watcher");
    parked.matches(replay,"actual currently applied mapped raw stages and true watcher survive successful admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    play(*sibling,Action::ChoosePet,1,Action::SelectSkill,0,-2);
    CHECK(watch(other,0) == handle,"genuine source switch keeps the original TEAM watcher, only new active HP changes");
    const Exact alternate(other);

    for (int i=1; i<=3; ++i) {
        const Action foe = i == 1 ? Action::Skip : Action::SelectSkill;
        const int slot = i == 2 ? 1 : 0, delta = i == 2 ? -2 : 0;
        const Exact before(direct.context());
        play(*fork,Action::Skip,0,foe,slot,delta);
        before.matches(direct.context(),"actual clone callback cannot advance straight original combat");
        play(direct,Action::Skip,0,foe,slot,delta);
        Exact(direct.context()).matches(replay,"continued real HP, PP, grades, timers, buckets, RNG and tape match");
        parked.matches(root,"live copied callbacks cannot advance source's already applied real drops");
        alternate.matches(other,"the true replacement target remains independent");
    }
    CHECK(watch(replay,0) < 0 && watch(root,0) == handle,"actual original three-round TEAM lifetime expires branch-locally");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
