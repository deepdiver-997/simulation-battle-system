// 20486 and 11132 retain distinct accuracy and Ancient Sleep rolls. A real
// Modern ward does not intercept the Ancient cast; 20050 does.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kCast = 20486, kAttack = 11132, kBasic = 10037;
constexpr int kAncient = 20050, kModern = 28169, kSleep = int(AbnormalStatusId::Sleep);

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"sleep caster",{kCast,kAttack,kBasic,kBasic,kBasic},200,220,6500);
    const auto foe = scenario::make_pet(2,"sleep target",{kBasic,kAncient,kModern,kBasic,kBasic},140,180,6500);
    const auto reserve = scenario::make_pet(3,"sleep reserve",{kBasic,kAncient,kModern,kBasic,kBasic},140,180,7100);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx) { return ctx.abnormal_status_end_round[kFoe][kSleep]; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real selected actions advance exactly one round");
}

const RuleTicket* modern(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) if (t.source_effect_id == 1440) return &t;
    return nullptr;
}

struct Cast { int accuracy, status_roll, red, end; bool operator==(const Cast&) const = default; };

Cast cast(Source& game,int index,int ward=0) {
    const auto& ctx = game.context();
    if (ward) {
        turn(game,Action::Skip,0,Action::SelectSkill,ward);
        CHECK(ctx.is_immune(kFoe,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT,kSleep),"the actual opposing attribute move established protection");
        if (ward == 2) CHECK(modern(ctx) && modern(ctx)->remaining_counts == 1,"real Modern ward has one available charge");
    }
    const auto& move = pet(ctx,kOwner).skills[index];
    check_native(move,16,{index == 0 ? 100 : 10});
    CHECK(move.id == (index == 0 ? kCast : kAttack) && move.type == (index == 0 ? SkillType::Attribute : SkillType::Special) &&
              move.power == (index == 0 ? 0 : 120) && move.accuracy == (index == 0 ? 90 : 95) && !move.must_hit &&
              move.maxPP == (index == 0 ? 20 : 10) && move.priority == 0 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),
          "both complete original moves retain distinct accuracy, native chance and finite PP");
    const int round = ctx.roundCount, pp = move.pp, hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100;
    const bool hit = accuracy < move.accuracy;
    const int status_roll = index == 1 && hit ? witness.next()%100 : -1;
    if (index == 1 && hit) witness.next();  // Normal red variance follows the native skill effect.
    const bool attempts = hit && (index == 0 || status_roll < 10);
    const bool applies = attempts && ward != 1;
    turn(game,Action::SelectSkill,index);
    const int red = hit && index == 1 ? ctx.ws.raw_attack_damage[kOwner] : 0;
    const int end = applies ? round+2 : 0;
    CHECK(move.pp == pp-1 && hp-pet(ctx,kFoe).hp() == red && (index == 0 || !hit || red > 0) &&
              raw(ctx) == end && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "real accuracy, red variance and declared Ancient chance agree with physical HP, timer, finite PP and RNG");
    if (ward == 2) CHECK(modern(ctx) && modern(ctx)->remaining_counts == 1,"a successful Ancient application leaves Modern charge intact");
    for (auto event : {EventType::EVENT_ANOMALY_APPLIED,EventType::EVENT_ANOMALY_IMMUNED}) {
        const int expected = event == EventType::EVENT_ANOMALY_APPLIED ? int(applies) : int(attempts && ward == 1);
        CHECK_EQ(count_events(ctx,from,[event](const BattleEvent& e) {
            return e.type == event && e.actor == kOwner && e.target == kFoe && e.amount == kSleep;
        }),expected,"actual Sleep application and Ancient immunity are distinguished from a miss or failed chance");
    }
    std::cout << "16: move=" << move.id << " accuracy=" << accuracy << " chance=" << status_roll
              << " red=" << red << " end=" << end << " ward=" << ward << std::endl;
    return {accuracy,status_roll,red,end};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG differ");
    }
};

void defend(auto& game,bool sleeps,bool switch_out=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    const int pp = move.pp, hp = pet(ctx,kOwner).hp();
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::Skip,0,switch_out ? Action::ChoosePet : Action::SelectSkill,switch_out ? 1 : 0);
    CHECK_EQ(move.pp,pp-int(!sleeps && !switch_out),"16 copied Ancient Sleep blocks the actual selected finite-PP attack");
    CHECK((pet(ctx,kOwner).hp() == hp) == (sleeps || switch_out) && ctx.rng().draw_count() == draws+int(!sleeps && !switch_out),
          "normal red and its variance are absent only for a genuine blocked choice or switch");
}

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), immune(fixture(),1234u), chance_hit(fixture(),65u), chance_fail(fixture(),1234u), miss(fixture(),14u);
    const auto first = cast(mother,0,2), independent = cast(direct,0,2), blocked = cast(immune,0,1);
    const auto proc = cast(chance_hit,1), rejected = cast(chance_fail,1), missed = cast(miss,1);
    CHECK(first == independent && first.end > 0 && blocked.accuracy == first.accuracy && blocked.end == 0 &&
              proc.status_roll == 9 && proc.red > 0 && proc.end > 0 && rejected.status_roll >= 10 && rejected.red > 0 &&
              rejected.end == 0 && missed.accuracy == 98 && missed.red == 0 && missed.end == 0,
          "real low-probability success and failure, miss and both immunity tiers exercised independently");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real Sleep and intact Modern ward reach the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(raw(replay),first.end,"16 clone retains the actual Ancient Sleep raw timer");
    CHECK(replay.has_active_abnormal_status(kFoe,kSleep) && !replay.has_active_abnormal_status(kOwner,kSleep),"copied real sleep is active only on its actual target");
    parked.matches(replay,"actual Sleep and intact protection survive clone admission");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    defend(*sibling,false,true);
    CHECK(other.on_stage[kFoe] == 1 && raw(other) == 0,"an actually switched-in pet does not inherit Sleep");
    defend(*sibling,false);
    const Exact alternate(other);
    for (bool asleep : {true,false}) {
        const Exact prior(direct.context());
        defend(*fork,asleep);
        prior.matches(direct.context(),"fork cannot advance independent real Sleep");
        defend(direct,asleep);
        CHECK(!replay.has_active_abnormal_status(kFoe,kSleep),"actual Sleep expiry is exclusive at the original deadline");
        Exact(direct.context()).matches(replay,"actual follow-up matches raw timers, HP, finite PP, stages, timing buckets, RNG and tape");
        parked.matches(root,"mother's real Sleep remains unchanged");
        alternate.matches(other,"actual replacement's legal distinct continuation remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
