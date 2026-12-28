// Real 25872 [191,1077,1065] installs 1077 at ROUND_START. The implemented
// window applies Fear even without an incoming attack; a genuine ward shows
// the existing failed-application seal path. No hit watcher is synthesized.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 25872, kAncient = 20050, kBoost = 20010, kBasic = 10037;
constexpr int kFear = int(AbnormalStatusId::Fear);
constexpr State kTiming = State::BATTLE_ROUND_START;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"fear window caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,180,6000);
    const auto foe = scenario::make_pet(2,"fear window target",{kAncient,kBoost,kBasic,kBasic,kBasic},140,180,6000);
    const auto reserve = scenario::make_pet(3,"fear window reserve",{kMove,kBasic,kBasic,kBasic,kBasic},200,180,6600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx) { return ctx.abnormal_status_end_round[kFoe][kFear]; }

const ContinuousEffect* window(const BattleContext& ctx) {
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.source_id_ == 1077) return &node;
    }
    return nullptr;
}

void live(const BattleContext& ctx,int cast_round) {
    const auto* node = window(ctx);
    CHECK(node && node->getTriggerState() == kTiming && node->owner() == kOwner && node->scope_ == EffectScope::ON_STAGE &&
              node->getRegisteredRound() == cast_round && node->getDurationRounds() == 3 &&
              node->valid_id_ == ctx.round_effect_valid_id[kOwner] && !node->once_ && !node->isExpired(ctx.roundCount),
          "original active 1077 node retains round-start scope, epoch, owner and expiry");
    const auto& e = *node->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[1].effect;
    CHECK((e.id == 1077 && EffectFactory::is_clone_audited(e) && !e.args.extra && e.logic == cast.logic &&
           e.args.owned_int_args == std::vector{kOwner,kFoe,kFear,2} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{4}),"genuine 1077 window keeps its self-owned original payload and function identity");
}

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real choices reach the next legal decision");
}

int start(Source& game,bool immune=false) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kOwner).skills[0];
    const auto& hit = skill.effectBranches().at(SkillExecResult::HIT);
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.accuracy == 100 && skill.must_hit &&
              skill.priority == 0 && skill.maxPP == 5 && skill.carryEffects.empty() && hit.size() == 3,
          "full original 25872 keeps its accuracy, finite PP, base priority and three real clauses");
    constexpr std::array ids {191,1077,1065};
    const std::array expected {std::vector{kOwner,kFoe,4},std::vector{kOwner,kFoe,3,kFear,2},std::vector{kOwner,kFoe,4,3,2}};
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == expected[i] && !e.args.extra &&
                  !Skills::is_parsed_unit_effect(e) && EffectFactory::is_clone_audited(e),"all authentic co-carriers run in DB order");
    }
    check_native(pet(ctx,kFoe).skills[0],48,{5});
    const int round = ctx.roundCount;
    const auto rng = cursor(ctx);
    turn(game,Action::SelectSkill,0,immune ? Action::SelectSkill : Action::Skip);
    CHECK(skill.pp == 4 && cursor(ctx) == rng && raw(ctx) == 0 && ctx.event_center_.watchers().empty(),
          "cast itself uses real finite PP and leaves no immediate Fear or fictitious on-hit listener");
    CHECK_EQ(ctx.is_immune(kFoe,ImmunityType::ANOMALY,kTiming,kFear),immune,"only the real Ancient cast arms the alternate target's immunity");
    live(ctx,round);
    return round;
}

void tick(auto& game,bool active,bool swap=false) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const std::array old_use {ctx.skill_use_seq[0],ctx.skill_use_seq[1]};
    const int epoch = ctx.round_effect_valid_id[kOwner];
    turn(game,swap ? Action::ChoosePet : Action::Skip,swap ? 1 : 0,Action::Skip);
    CHECK(std::ranges::equal(ctx.skill_use_seq,old_use),"no actual skill use or incoming attack drives the original tick");
    int applications = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& event : sample.events) {
            if (event.type != EventType::EVENT_ANOMALY_APPLIED || event.actor != kOwner ||
                event.target != kFoe || event.amount != kFear) continue;
            CHECK_EQ(sample.state,int(kTiming),"actual Fear is applied at the original round-start sample");
            ++applications;
        }
    }
    CHECK_EQ(applications,int(active),"1077 copied live round-start node applies the original Fear without an incoming attack");
    if (active) CHECK_EQ(raw(ctx),round+2,"actual round-start Fear retains its two-round absolute timer");
    if (swap) CHECK(ctx.on_stage[kOwner] == 1 && ctx.round_effect_valid_id[kOwner] != epoch,
                    "the true caster replacement invalidates the original stage window before it can tick");
    if (!active) CHECK(!ctx.has_active_abnormal_status(kFoe,kFear),"original node expiry does not refresh prior Fear");
    std::cout << "1077: round=" << round << " owner slot=" << ctx.on_stage[kOwner] << " tick=" << active
              << " raw=" << raw(ctx) << std::endl;
}

void immune_tick(auto& game) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const auto& skill = pet(ctx,kFoe).skills[1];
    check_native(skill,4,{0,100,2});
    const int pp = skill.pp;
    turn(game,Action::Skip,0,Action::SelectSkill,1);
    CHECK(raw(ctx) == 0 && skill.pp == pp-1 && ctx.ability_levels[kFoe][0] == 0,
          "true Ancient immunity prevents Fear; the actually selected boost pays PP but its effect is sealed");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_IMMUNED && e.actor == kOwner && e.target == kFoe && e.amount == kFear;
    }),1,"genuine immunity event is evidence for the failed application path");
    const auto& tickets = ctx.rule_center_.entries();
    CHECK(std::ranges::any_of(tickets,[&](const auto& t) {
        return t.source_effect_id == 1077 && t.source_owner == kOwner && t.target == kFoe && t.category == RuleCategory::SKILL_BAN &&
               !ctx.rule_center_.is_expired(t,ctx.roundCount);
    }),"original failed application leaves a real live seal ticket");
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
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), protected_target(fixture(),kSeed);
    const int cast_round = start(mother);
    CHECK_EQ(start(direct),cast_round,"independent complete original skill use opens the same window");
    start(protected_target,true);
    auto guard = protected_target.clone();
    immune_tick(*guard);
    immune_tick(protected_target);
    Exact(protected_target.context()).matches(guard->context(),"independent true immunity and sealing outcome agree");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual original window starts at the same decision");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    tick(*sibling,false,true);
    tick(*sibling,false);
    const Exact swapped(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    for (bool active : {true,true,false}) {
        const Exact before(direct.context());
        tick(*fork,active);
        before.matches(direct.context(),"the cloned original tick does not advance independent play");
        tick(direct,active);
        Exact(direct.context()).matches(replay,"actual round-start HP, PP, stages, windows, timers, RNG and tape match");
        parked.matches(root,"the source actual round-start window and timer stay parked");
        swapped.matches(other,"the alternate switched target and its timer stay parked");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
