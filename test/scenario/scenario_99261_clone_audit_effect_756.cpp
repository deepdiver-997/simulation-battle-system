// Native 19529 and 34172 declare genuine Fear or Sleep at 30 percent.
// True Modern reflection and Ancient immunity keep their original routes.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kFearMove = 19529, kSleepMove = 34172, kBasic = 10037, kReflect = 22240, kAncient = 20050;
constexpr int kFear = int(AbnormalStatusId::Fear), kSleep = int(AbnormalStatusId::Sleep);

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"modern caster",{kFearMove,kSleepMove,kBasic,kBasic,kBasic},200,220,6600);
    const auto foe_moves = std::array{kBasic,kReflect,kAncient,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"modern target",foe_moves,140,180,7000);
    const auto reserve = scenario::make_pet(3,"modern reserve",foe_moves,140,180,7300);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx,int side,int status) { return ctx.abnormal_status_end_round[side][status]; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"true submitted turn advances one original round");
}

struct Grant { int red,end; bool operator==(const Grant&) const = default; };

Grant cast(Source& game,int slot,int accuracy,int chance,int ward=0) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int status = slot == 0 ? kFear : kSleep;
    check_native(move,756,{30,status});
    CHECK(move.id == (slot == 0 ? kFearMove : kSleepMove) && move.type == (slot == 0 ? SkillType::Special : SkillType::Physical) &&
              move.power == (slot == 0 ? 130 : 140) && move.accuracy == (slot == 0 ? 95 : 98) && !move.must_hit &&
              move.priority == 0 && move.maxPP == (slot == 0 ? 10 : 5) && move.carryEffects.empty(),"both original modern status carriers preserve authentic accuracy and finite PP");
    if (ward) {
        check_native(pet(ctx,kFoe).skills[ward],ward == 1 ? 191 : 48,{ward == 1 ? 3 : 5});
        turn(game,Action::Skip,0,Action::SelectSkill,ward);
        CHECK(ctx.is_immune(kFoe,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT,status),"selected true ward installed its original independent status protection");
    }
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    CHECK_EQ(witness.next()%100,accuracy,"actual natural hit ticket is distinct from declared Modern attachment");
    const bool hits = accuracy < move.accuracy;
    if (hits) {
        CHECK_EQ(witness.next()%100,chance,"original declared use-time probability takes one actual draw");
        witness.next();
    }
    const bool proc = hits && chance < 30;
    const int end = proc && ward != 2 ? round+2 : 0;
    turn(game,Action::SelectSkill,slot);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(move.pp == pp-1 && hp-pet(ctx,kFoe).hp() == red && (red > 0) == hits && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              raw(ctx,kFoe,status) == (ward == 0 ? end : 0) && raw(ctx,kOwner,status) == (ward == 1 ? end : 0),
          "real red stays independent of failed chance, true reflection, Ancient immunity and natural miss");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_ATTACH_LOW_CHANCE && e.actor == kOwner && e.target == kFoe && e.amount == 30;
    }),int(hits),"actual low-chance declared event records 30 only on a real hit");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == (ward == 1 ? kFoe : kOwner) &&
               e.target == (ward == 1 ? kOwner : kFoe) && e.amount == status;
    }),int(end > 0),"actual native status attaches to the original target or genuinely reflects to the original caster");
    if (ward == 2) CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_IMMUNED && e.actor == kOwner && e.target == kFoe && e.amount == status;
    }),int(proc),"true Ancient immunity uniquely records the stopped native status");
    std::cout << "756: move=" << move.id << " accuracy=" << accuracy << " chance=" << chance << " red=" << red
              << " end=" << end << " ward=" << ward << std::endl;
    return {red,end};
}

void attack(auto& game,bool fear) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::Skip,0,Action::SelectSkill);
    CHECK_EQ(move.pp,pp-int(!fear),"756 copied real Modern Fear blocks actual attempted finite PP use");
    CHECK((pet(ctx,kOwner).hp() == hp) == fear && ctx.rng().draw_count() == draws+int(!fear),
          "actual fear prevention is independent from the follow-up original normal red draw");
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
    Source mother(fixture(),65u), direct(fixture(),65u), sleep(fixture(),65u), warded(fixture(),65u), reflected(fixture(),65u),
        failed(fixture(),1234u), missed(fixture(),14u);
    const auto first = cast(mother,0,55,9), independently = cast(direct,0,55,9), slept = cast(sleep,1,55,9);
    const auto immune = cast(warded,0,55,9,2), reflect = cast(reflected,0,55,9,1);
    CHECK(first == independently && first.end == 2 && slept.end == 2 && first.red == immune.red && first.red == reflect.red &&
              immune.end == 0 && reflect.end == 3 && cast(failed,0,38,52).end == 0 && cast(missed,0,98,-1).red == 0,
          "true Fear and alternate Sleep, original probability rejection, natural miss, genuine immunity and reflection all differ in status rather than red");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"genuine attached Modern Fear reaches the same original decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(raw(replay,kFoe,kFear),first.end,"756 clone retains the actual declared Modern Fear timer");
    parked.matches(replay,"actual non-default Fear and normal red retain exact isolated materialization");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::Skip,0,Action::ChoosePet,1);
    CHECK(other.on_stage[kFoe] == 1 && raw(other,kFoe,kFear) == 0 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "true replacement clears only the active abnormal state and retains real prior target damage");
    attack(*sibling,false);
    const Exact alternate(other);
    for (bool fear : {true,false}) {
        const Exact before(direct.context());
        attack(*fork,fear);
        before.matches(direct.context(),"copied real Fear and expiry cannot advance straight play");
        attack(direct,fear);
        CHECK(!replay.has_active_abnormal_status(kFoe,kFear),"actual Fear deadline is exclusive");
        Exact(direct.context()).matches(replay,"real continued HP, PP, levels, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"source remains on original Fear decision");
        alternate.matches(other,"later real attacks cannot advance the alternate switch branch");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
