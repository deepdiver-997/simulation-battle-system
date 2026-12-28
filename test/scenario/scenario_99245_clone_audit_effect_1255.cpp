// Real 25744 [191,1255,570]: the existing value-captured HIT watcher uses
// the non-probabilistic anomaly primitive even with the original 70 argument.
// Ancient immunity drives its genuine round-end percent compensation.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 25744, kAncient = 20050, kBasic = 10037;
constexpr int kAttempt = 990125501, kSuccess = 990125503, kStatus = int(AbnormalStatusId::Incinerate), kMax = 12000;
constexpr State kSettle = State::BATTLE_ROUND_END;
constexpr unsigned kSeed = 14u;

std::array<SeerRobot,2> fixture() {
    const std::array<int,5> moves{kMove,kBasic,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"per-use anomaly caster",moves,200,200,7400);
    const auto reserve = scenario::make_pet(2,"per-use anomaly reserve",moves,200,200,8000);
    const auto foe = scenario::make_pet(3,"per-use anomaly target",{kAncient,kBasic,kBasic,kBasic,kBasic},150,160,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx) { return ctx.abnormal_status_end_round[kFoe][kStatus]; }

const ContinuousEffect* settle(const BattleContext& ctx) {
    for (const auto& [key,node] : ctx.skills_effects.at(kSettle,kOwner)) {
        if (node.source_id_ == 1255) return &node;
    }
    return nullptr;
}

void watcher(const BattleContext& ctx,int handle,int opened) {
    const auto& entries = ctx.event_center_.watchers();
    const auto it = entries.find(handle);
    CHECK(it != entries.end() && entries.size() == 1,"actual original watcher handle remains valid");
    const auto& w = it->second;
    CHECK(w.type == EventType::EVENT_HIT && w.owner == kOwner && w.register_round == opened && w.duration_rounds == 4 &&
              !w.once && w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 && w.source_effect_id == 0 && w.fn && w.clone_copyable,
          "preserve the original TEAM scope, owner, duration and value-captured callback");
}

void settle_shape(const BattleContext& ctx,int opened) {
    const auto* node = settle(ctx);
    CHECK(node && node->getTriggerState() == kSettle && node->owner() == kOwner && node->getRegisteredRound() == opened &&
              node->getDurationRounds() == -1 && node->scope_ == EffectScope::ON_STAGE && !node->once_ &&
              node->valid_id_ == ctx.round_effect_valid_id[kOwner],"preserve original round-end checker and its on-stage scope");
    const auto& e = *node->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[1].effect;
    CHECK((e.id == 1255 && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner,kFoe,0,opened+4,0,0,3} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{7}),"actual settle uses the original self-owned seven-int payload and registered identity");
}

void turn(auto& game,Action own,int slot,Action foe=Action::Skip) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual chosen actions reach the next real decision");
}

int open(Source& game,bool immune=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {191,1255,570};
    const std::array args {std::vector{kOwner,kFoe,5},std::vector{kOwner,kFoe,4,70,kStatus,3},std::vector{kOwner,kFoe,1}};
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit && move.maxPP == 5 &&
              move.priority == 0 && move.carryEffects.empty() && hit.size() == ids.size(),"real carrier keeps full original 25744 and finite PP");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && !e.args.extra &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e),"preserve all original native argument groups");
    }
    check_native(pet(ctx,kFoe).skills[0],48,{5});
    const auto rng = cursor(ctx);
    const int opened = ctx.roundCount;
    turn(game,Action::SelectSkill,0,immune ? Action::SelectSkill : Action::Skip);
    CHECK(move.pp == 4 && cursor(ctx) == rng && raw(ctx) == 0 && battle_int_slot(ctx,kAttempt) == -1 &&
              !battle_int_slot(ctx,kSuccess),"actual cast arms both original nodes after its own hit; no synthetic attempt or result");
    CHECK_EQ(ctx.event_center_.watchers().size(),1u,"real cast owns one actual HIT watcher");
    watcher(ctx,ctx.event_center_.watchers().begin()->first,opened);
    settle_shape(ctx,opened);
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(),[&](const auto& t) {
        return t.source_effect_id == 570 && t.target == kOwner && t.category == RuleCategory::IMMUNE;
    }),"actual original 570 co-carrier still issues its real counted damage immunity");
    return opened;
}

enum class Result { Inactive, Applied, Immune };

void impact(auto& game,Result result) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const auto& move = pet(ctx,kOwner).skills[1];
    const int pp = move.pp, round = ctx.roundCount;
    const auto rng = cursor(ctx);
    SbsRng probe(ctx.rng());
    const int ticket = probe.next()%100;
    const auto prior = battle_int_slot(ctx,kAttempt);
    const auto prior_result = battle_int_slot(ctx,kSuccess);
    turn(game,Action::SelectSkill,1);
    CHECK(move.id == kBasic && move.must_hit && move.pp == pp-1 && ctx.ws.raw_attack_damage[kOwner] > 0 &&
              ctx.rng().draw_count() == rng.second+1 && ctx.rng().state() == probe.state(),
          "ordinary real hit consumes finite PP and variance but no actual 1255 probability die");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kStatus;
    }),int(result == Result::Applied),"1255 copied HIT watcher emits the actual original Incinerate on a real in-window hit");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_IMMUNED && e.actor == kOwner && e.target == kFoe && e.amount == kStatus;
    }),int(result == Result::Immune),"only the real Ancient ward generates the intended failed application");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.amount == kMax/3 && e.damage_kind == int(DamageKind::PERCENT_VALUE) && e.state == int(kSettle);
    }),int(result == Result::Immune),"1255 copied round-end node pays the actual one-third fallback after genuine immunity");
    if (result == Result::Applied) {
        CHECK(raw(ctx) == round+2 && battle_int_slot(ctx,kAttempt) == round && battle_int_slot(ctx,kSuccess) == 1,
              "genuine success retains its actual typed outcome and raw timer at the following decision");
    } else if (result == Result::Immune) {
        CHECK(!ctx.has_active_abnormal_status(kFoe,kStatus) && battle_int_slot(ctx,kAttempt) == -1 && battle_int_slot(ctx,kSuccess) == 0,
              "true immunity leaves no Incinerate and its paid fallback clears the attempt marker");
    } else {
        CHECK(battle_int_slot(ctx,kAttempt) == prior && battle_int_slot(ctx,kSuccess) == prior_result,
              "expired original hit watcher cannot update either genuine typed marker");
    }
    std::cout << "1255: round=" << round << " caster=" << ctx.on_stage[kOwner] << " next-ticket=" << ticket
              << " result=" << int(result) << " raw=" << raw(ctx) << " foe HP=" << pet(ctx,kFoe).hp() << std::endl;
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round,label << ": exact raw timers differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), immune(fixture(),kSeed);
    const int opened = open(mother);
    CHECK_EQ(open(direct),opened,"independent real opening arms the original watcher at the same round");
    open(immune,true);
    auto warded = immune.clone();
    impact(*warded,Result::Immune);
    impact(immune,Result::Immune);
    Exact(immune.context()).matches(warded->context(),"true independent blocked application reproduces actual round-end compensation");
    const auto& root = mother.context();
    const int handle = root.event_center_.watchers().begin()->first;
    const Exact parked(root);
    parked.matches(direct.context(),"independent real openings reproduce initial native window and typed storage");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1);
    CHECK(other.on_stage[kOwner] == 1,"actual caster replacement occurs on the genuinely different branch");
    watcher(other,handle,opened);
    impact(*sibling,Result::Applied);
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const auto paired = [&](auto apply) {
        const Exact before(direct.context());
        apply(*fork);
        before.matches(direct.context(),"actual cloned input leaves independent play parked");
        apply(direct);
        Exact(direct.context()).matches(replay,"matching real HP, PP, stages, raw timers, typed storage, buckets, RNG and tape");
        parked.matches(root,"clone doesn't consume the original hit watcher or its prior typed state");
        alternate.matches(other,"the actually switched caster and its successful reaction stay separate");
    };
    paired([](auto& game) { impact(game,Result::Applied); });
    while (replay.roundCount < opened+4) paired([](auto& game) { turn(game,Action::Skip,0); });
    paired([](auto& game) { impact(game,Result::Inactive); });
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
