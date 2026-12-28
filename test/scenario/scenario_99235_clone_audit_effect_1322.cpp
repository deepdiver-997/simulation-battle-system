// Real 26892 [191,47,1322,843] arms a value-only TEAM watcher. Genuine
// mixed damage proves only the landed red counts; Ancient immunity causes
// the original all-six fallback instead of applying Fear.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 26892, kAncient = 20050, kMixed = 19781, kBasic = 10037;
constexpr int kFear = int(AbnormalStatusId::Fear), kPink = 250;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const std::array<int,5> moves{kMove,kBasic,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"hit response caster",moves,200,190,6500);
    const auto reserve = scenario::make_pet(2,"hit response reserve",moves,200,190,6700);
    const auto foe = scenario::make_pet(3,"hit response attacker",{kAncient,kMixed,kBasic,kBasic,kBasic},140,240,6100);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx) { return ctx.abnormal_status_end_round[kFoe][kFear]; }

void turn(auto& game,Action own,int slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"submitted original choices advance one real round");
}

void watch(const BattleContext& ctx,int handle,int round) {
    const auto& watchers = ctx.event_center_.watchers();
    const auto it = watchers.find(handle);
    CHECK(watchers.size() == 1 && it != watchers.end(),"exactly one genuine original 1322 TEAM listener");
    const auto& w = it->second;
    CHECK(w.type == EventType::EVENT_TAKE_DAMAGE && w.owner == kOwner && w.register_round == round && w.duration_rounds == 4 &&
              w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 && w.source_effect_id == 0 && !w.once && w.fn && w.clone_copyable,
          "the original callback retains all timing, lifetime, scope and identity fields");
}

int open(Source& game,bool immune=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {191,47,1322,843};
    const std::array args {std::vector{kOwner,kFoe,4},std::vector{kOwner,kFoe,4},
                           std::vector{kOwner,kFoe,4,100,kFear,1},std::vector{kOwner,kFoe,2,2}};
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 95 &&
              move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty() && hit.size() == ids.size(),
          "complete original four-clause attribute preserves its actual skill flags and finite PP");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && !Skills::is_parsed_unit_effect(e),"all co-carriers and original argument positions are intact");
    }
    check_native(pet(ctx,kFoe).skills[0],48,{5});
    const int round = ctx.roundCount;
    const auto rng = cursor(ctx);
    CHECK(ctx.event_center_.watchers().empty(),"start without a synthetic watcher");
    turn(game,Action::SelectSkill,0,immune ? Action::SelectSkill : Action::Skip);
    CHECK(move.pp == 4 && cursor(ctx) == rng && raw(ctx) == 0,"genuine complete attribute arms a watcher without already trying Fear");
    CHECK_EQ(ctx.event_center_.watchers().size(),1u,"one listener was actually attached");
    watch(ctx,ctx.event_center_.watchers().begin()->first,round);
    return round;
}

void incoming(auto& game,bool active,bool immune=false,bool swap=false) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const auto& victim = swap ? ctx.seerRobot[kOwner].elfPets[1] : pet(ctx,kOwner);
    const auto& attack = pet(ctx,kFoe).skills[1];
    check_native(attack,93,{100,kPink});
    CHECK(attack.id == kMixed && attack.must_hit && attack.maxPP == 5,"use the genuine mixed red and fixed carrier with finite PP");
    const int hp = victim.hp(), pp = attack.pp, round = ctx.roundCount;
    const auto draws = ctx.rng().draw_count();
    turn(game,swap ? Action::ChoosePet : Action::Skip,swap ? 1 : 0,Action::SelectSkill,1);
    const auto count = [&](EventType type) {
        return count_events(ctx,from,[&](const auto& e) {
            return e.type == type && e.actor == kOwner && e.target == kFoe && e.amount == kFear;
        });
    };
    CHECK_EQ(count(EventType::EVENT_ANOMALY_APPLIED),int(active && !immune),
             "1322 cloned TEAM watcher applies actual Fear only on genuine landed incoming red");
    CHECK_EQ(count(EventType::EVENT_ANOMALY_IMMUNED),int(active && immune),"true immunity interrupts exactly one real anomaly application");
    if (active && !immune) CHECK_EQ(raw(ctx),round+2,"the actual red watcher creates the two-round absolute Fear timer");
    else CHECK(!ctx.has_active_abnormal_status(kFoe,kFear),"blocked or expired real watcher leaves no active Fear");
    for (int stat=0; stat<6; ++stat) {
        CHECK_EQ(ctx.ability_levels[kFoe][stat],active && immune ? -1 : 0,"only true failed application triggers six original drops");
    }
    const int red = ctx.ws.raw_attack_damage[kFoe];
    CHECK(red > 0 && attack.pp == pp-1 && victim.hp() == hp-red-kPink && ctx.rng().draw_count() == draws+1,
          "actual fixed plus red damage still land; a 100 percent declaration uses no chance draw");
    std::vector<int> order;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner) order.push_back(e.damage_kind);
        if ((e.type == EventType::EVENT_ANOMALY_APPLIED || e.type == EventType::EVENT_ANOMALY_IMMUNED) &&
            e.actor == kOwner && e.target == kFoe && e.amount == kFear) order.push_back(-1);
        return false;
    });
    auto expected = std::vector{int(DamageKind::FIXED),int(DamageKind::NORMAL)};
    if (active) expected.push_back(-1);
    CHECK(order == expected,"true fixed damage does not trigger the watcher before the real red event");
    std::cout << "1322: round=" << round << " slot=" << ctx.on_stage[kOwner] << " fear=" << raw(ctx)
              << " immune=" << immune << " Attack=" << ctx.ability_levels[kFoe][0] << " red=" << red << std::endl;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": original raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), immune(fixture(),kSeed);
    const int opened = open(mother);
    CHECK_EQ(open(direct),opened,"actual original casts start the same native watcher lifetime");
    open(immune,true);
    auto blocked = immune.clone();
    incoming(*blocked,true,true);
    incoming(immune,true,true);
    Exact(immune.context()).matches(blocked->context(),"independent true Ancient blocker matches weak stages and tape");
    const auto& root = mother.context();
    const int handle = root.event_center_.watchers().begin()->first;
    const Exact parked(root);
    parked.matches(direct.context(),"independent original TEAM reaction state matches before triggering");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    incoming(*sibling,true,false,true);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp(),
          "the real reserve receives damage yet inherits the unchanged TEAM listener");
    watch(other,handle,opened);
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto paired = [&](auto apply) {
        const Exact prior(direct.context());
        apply(*fork);
        prior.matches(direct.context(),"one actual branch cannot advance straight play");
        apply(direct);
        Exact(direct.context()).matches(replay,"same true choices preserve HP, PP, stages, raw timers, RNG, buckets and tape");
        parked.matches(root,"copy does not consume the source's actual reaction or old HP");
        alternate.matches(other,"copy does not advance the actual switched sibling");
    };
    paired([](auto& game) { incoming(game,true); });
    watch(replay,handle,opened);
    while (replay.roundCount < opened+4) paired([](auto& game) { turn(game,Action::Skip,0,Action::Skip); });
    paired([](auto& game) { incoming(game,false); });
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
