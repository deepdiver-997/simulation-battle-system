// Real 22638 [190:5] attaches a persistent TEAM listener with a typed deadline.
// The authentic 19781 fixed and red events exercise its actual TAKE_DAMAGE filter.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kWard = 22638, kBoost = 20010, kMixed = 19781, kBasic = 10037;
constexpr int kEnd = 99400010, kGuard = 99400012, kPink = 250;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"damage watcher",{kWard,kBasic,kBasic,kBasic,kBasic},200,190,5500);
    const auto reserve = scenario::make_pet(2,"damage watcher reserve",{kWard,kBasic,kBasic,kBasic,kBasic},160,190,6000);
    const auto foe = scenario::make_pet(3,"mixed attacker",{kBoost,kMixed,kBasic,kBasic,kBasic},140,190,6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void watcher(const BattleContext& ctx,int handle,int cast_round) {
    const auto& entries = ctx.event_center_.watchers();
    const auto it = entries.find(handle);
    CHECK(it != entries.end() && entries.size() == 1,"190 retains exactly the original TEAM watcher handle");
    const auto& w = it->second;
    CHECK(w.type == EventType::EVENT_TAKE_DAMAGE && w.owner == kOwner && w.register_round == cast_round &&
              w.duration_rounds == 0 && !w.once && w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 &&
              w.source_effect_id == 0 && w.fn && w.clone_copyable,
          "preserve original watcher flags, owner, round, callback and scope");
}

void stored(const BattleContext& ctx,int end) {
    CHECK(ctx.plugin_storage.size() == 2 && battle_int_slot(ctx,kEnd) == end && battle_int_slot(ctx,kGuard) == 1,
          "actual expiry and registration guard remain separate typed integers");
}

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual inputs advance exactly one round");
}

int start(Source& game) {
    const auto& ctx = game.context();
    const auto& ward = pet(ctx,kOwner).skills[0];
    const auto& boost = pet(ctx,kFoe).skills[0];
    check_native(ward,190,{5});
    check_native(boost,4,{0,100,2});
    CHECK(ward.id == kWard && ward.type == SkillType::Attribute && ward.maxPP == 10 && ward.must_hit &&
              ward.priority == 0 && ward.accuracy == 100 && ward.carryEffects.empty() && boost.id == kBoost && boost.must_hit &&
              ctx.plugin_storage.empty() && ctx.event_center_.watchers().empty(),
          "preflight full actual skill gates and the genuinely empty watcher and storage");
    const int cast_round = ctx.roundCount;
    const auto rng = cursor(ctx);
    turn(game,Action::SelectSkill,0,Action::SelectSkill);
    CHECK(ward.pp == 9 && boost.pp == boost.maxPP-1 && ctx.ability_levels[kFoe][0] == 2 && cursor(ctx) == rng,
          "the two real attributes pay PP, establish the listener and leave an authentic enemy buff with no damage");
    stored(ctx,cast_round+5);
    return cast_round;
}

void mixed(auto& game,Action own,int own_slot,bool clears) {
    const auto& ctx = game.context();
    const auto& old = pet(ctx,kOwner);
    const int old_hp = old.hp();
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[own_slot] : old;
    const int hp = target.hp();
    const auto& attack = pet(ctx,kFoe).skills[1];
    check_native(attack,93,{100,kPink});
    CHECK(attack.id == kMixed && attack.must_hit && attack.accuracy == 95 && attack.maxPP == 5 &&
              attack.power == 140 && ctx.ability_levels[kFoe][0] == 2,
          "the complete genuine incoming attack starts with a real buff and both original damage clauses");
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    const int pp = attack.pp;
    const int round = ctx.roundCount;
    turn(game,own,own_slot,Action::SelectSkill,1);
    CHECK_EQ(ctx.ability_levels[kFoe][0],clears ? 0 : 2,"190 cloned TEAM watcher clears the actual Attack boost on incoming damage");
    const int red = ctx.ws.raw_attack_damage[kFoe];
    CHECK(attack.pp == pp-1 && red > 0 && target.hp() == hp-red-kPink && ctx.rng().draw_count() == draws+1,
          "real fixed and red hit the active slot and only red variance consumes RNG");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == own_slot && old.hp() == old_hp,"actual switch redirects both damage segments");
    std::vector<int> events;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner) {
            CHECK((e.damage_kind == int(DamageKind::FIXED) && e.amount == kPink) ||
                  (e.damage_kind == int(DamageKind::NORMAL) && e.amount == red),"both distinct real damage events agree with HP");
            events.push_back(e.damage_kind);
        } else if (e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe) {
            CHECK_EQ(e.amount,1,"the clear event counts the single affected stage slot, not the two levels");
            events.push_back(-1);
        }
        return false;
    });
    const std::vector<int> expected = clears ? std::vector{int(DamageKind::FIXED),-1,int(DamageKind::NORMAL)}
                                             : std::vector{int(DamageKind::FIXED),int(DamageKind::NORMAL)};
    CHECK(events == expected,"190 reacts to true fixed damage before red, not merely to red or to selection");
    std::cout << "190: round=" << round << " slot=" << ctx.on_stage[kOwner] << " fixed=" << kPink << " red=" << red
              << " cleared=" << clears << std::endl;
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round,label << ": original raw timers differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed);
    const int opened = start(mother), end = opened+5;
    CHECK_EQ(start(direct),opened,"independent real original casts begin in the same round");
    const auto& root = mother.context();
    CHECK_EQ(root.event_center_.watchers().size(),1u,"the original cast registers one real listener");
    const int handle = root.event_center_.watchers().begin()->first;
    watcher(root,handle,opened);
    watcher(direct.context(),handle,opened);
    const Exact parked(root);
    parked.matches(direct.context(),"independent real ward and boost reach the same untouched decision");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    mixed(*sibling,Action::ChoosePet,1,true);
    watcher(other,handle,opened);
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto paired = [&](auto apply) {
        const Exact before(direct.context());
        apply(*fork);
        before.matches(direct.context(),"actual branch input has no effect on the independently running game");
        apply(direct);
        Exact(direct.context()).matches(replay,"matching original HP, PP, stages, typed storage, raw timers, RNG and tape");
        parked.matches(root,"the original boost and deadline stay parked");
        alternate.matches(other,"the actual switched sibling and its HP stay parked");
        watcher(replay,handle,opened);
        watcher(direct.context(),handle,opened);
    };
    paired([](auto& game) { mixed(game,Action::Skip,0,true); });
    paired([](auto& game) { turn(game,Action::Skip,0,Action::SelectSkill); });
    paired([](auto& game) {
        const auto& ctx = game.context();
        const int prior = pet(ctx,kFoe).hp();
        turn(game,Action::SelectSkill,1,Action::Skip);
        CHECK(pet(ctx,kFoe).hp() < prior && ctx.ability_levels[kFoe][0] == 2,
              "real outgoing damage cannot trigger the incoming-only listener");
    });
    while (replay.roundCount < end) paired([](auto& game) { turn(game,Action::Skip,0,Action::Skip); });
    stored(replay,end);
    paired([](auto& game) { mixed(game,Action::Skip,0,false); });
    const int refresh = replay.roundCount;
    paired([](auto& game) { mixed(game,Action::SelectSkill,0,true); });
    stored(replay,refresh+5);
    stored(direct.context(),refresh+5);
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
