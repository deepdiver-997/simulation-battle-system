// Actual 15583 tests real Frostbite; 33641 tests real Poison at 60%.
// The original probability draw precedes checking the source status.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kFromFrost = 15583, kFromPoison = 33641, kFrost = 20150, kPoison = 24951;
constexpr int kPlain = 20232, kWard = 20050, kBasic = 10037;
constexpr int kParaId = int(AbnormalStatusId::Paralysis), kFrostId = int(AbnormalStatusId::Frostbite), kPoisonId = int(AbnormalStatusId::Poison);

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"source-status caster",{kFromFrost,kFromPoison,kFrost,kPoison,kPlain},200,220,6300);
    const auto enemy = std::array{kBasic,kWard,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"source-status target",enemy,140,180,6700);
    const auto reserve = scenario::make_pet(3,"source-status replacement",enemy,130,170,7200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int para(const BattleContext& ctx) { return ctx.abnormal_status_end_round[kFoe][kParaId]; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual chosen original actions advance exactly one round");
}

void prepare(Source& game,int status,bool has_source,bool immune=false) {
    const auto& ctx = game.context();
    const int slot = !has_source ? 4 : status == kFrostId ? 2 : 3;
    if (has_source && status == kFrostId) check_native(pet(ctx,kOwner).skills[slot],14,{100});
    else if (has_source) check_native(pet(ctx,kOwner).skills[slot],11,{100});
    else check_native(pet(ctx,kOwner).skills[slot],63,{});
    if (immune) check_native(pet(ctx,kFoe).skills[1],48,{5});
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int pp = move.pp;
    const auto rng_before = ctx.rng().draw_count();
    const bool acts = has_source || status == kFrostId;
    turn(game,acts ? Action::SelectSkill : Action::Skip,slot,immune ? Action::SelectSkill : Action::Skip,int(immune));
    CHECK(move.pp == pp-int(acts) && ctx.has_active_abnormal_status(kFoe,status) == has_source && para(ctx) == 0 &&
              ctx.rng().draw_count() == rng_before+int(status == kFrostId),"real native source or plain control establishes only the intended prior state");
    if (immune) CHECK(ctx.is_immune(kFoe,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT,kParaId),
                       "actual later Ancient cast established protection after the prior source already landed");
}

struct Hit { int accuracy,chance,red,end; bool operator==(const Hit&) const = default; };

Hit cast(Source& game,int slot,bool condition,bool immune=false) {
    const auto& ctx = game.context();
    const auto& attack = pet(ctx,kOwner).skills[slot];
    const int status = slot == 0 ? kFrostId : kPoisonId;
    check_native(attack,572,{status,slot == 0 ? 100 : 60,kParaId});
    CHECK(attack.id == (slot == 0 ? kFromFrost : kFromPoison) && attack.type == SkillType::Physical &&
              attack.power == (slot == 0 ? 80 : 150) && attack.accuracy == (slot == 0 ? 100 : 95) && !attack.must_hit &&
              attack.priority == (slot == 0 ? 2 : 0) && attack.maxPP == (slot == 0 ? 20 : 5) && attack.carryEffects.empty(),
          "real complete native carriers preserve original source and destination IDs, lottery and finite PP");
    CHECK(ctx.has_active_abnormal_status(kFoe,status) == condition && para(ctx) == 0,"source before effect is actual attached Frostbite/Poison or its original absence");
    const int round = ctx.roundCount, pp = attack.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100;
    const bool lands = accuracy < attack.accuracy;
    const int chance = lands && slot == 1 ? witness.next()%100 : -1;
    if (lands) witness.next();
    const bool tries = lands && condition && (slot == 0 || chance < 60);
    const int end = tries && !immune ? round+2 : 0;
    turn(game,Action::SelectSkill,slot);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(attack.pp == pp-1 && para(ctx) == end && (red > 0) == lands && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual original native source-gated status is independent of natural red and early lottery even if source absent");
    for (const auto event : {EventType::EVENT_ANOMALY_APPLIED,EventType::EVENT_ANOMALY_IMMUNED}) {
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == event && e.actor == kOwner && e.target == kFoe && e.amount == kParaId;
        }),event == EventType::EVENT_ANOMALY_APPLIED ? int(end > 0) : int(tries && immune),"actual derived Paralysis or its genuine immunity has its own native event");
    }
    std::cout << "572: move=" << attack.id << " roll=" << accuracy << " chance=" << chance << " red=" << red
              << " source=" << condition << " exclusive Paralysis end=" << end << std::endl;
    return {accuracy,chance,red,end};
}

void attempt(auto& game,bool paralysed) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kFoe).skills[0];
    const int hp = pet(ctx,kOwner).hp(), pp = skill.pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::Skip,0,Action::SelectSkill);
    CHECK_EQ(skill.pp,pp-int(!paralysed),"572 copied derived Paralysis blocks the genuine selected finite-PP attack");
    CHECK((pet(ctx,kOwner).hp() == hp) == paralysed && ctx.rng().draw_count() == draws+int(!paralysed),"actual suppression consumes no outgoing normal red draw, whereas real expiry does");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), dry_frost(fixture(),1234u), protected_source(fixture(),1234u),
        toxin(fixture(),7u), dry_poison(fixture(),7u), fail(fixture(),2u), miss(fixture(),14u);
    prepare(mother,kFrostId,true);
    prepare(direct,kFrostId,true);
    prepare(dry_frost,kFrostId,false);
    prepare(protected_source,kFrostId,true,true);
    const auto first = cast(mother,0,true), indie = cast(direct,0,true), dry = cast(dry_frost,0,false), immune = cast(protected_source,0,true,true);
    CHECK(first == indie && first.end == 3 && first.red == dry.red && first.red == immune.red && dry.end == 0 && immune.end == 0,
          "same actual red and dice require a prior real Frostbite and absence of genuine Ancient immunity");
    prepare(toxin,kPoisonId,true);
    prepare(dry_poison,kPoisonId,false);
    prepare(fail,kPoisonId,true);
    prepare(miss,kPoisonId,true);
    const auto proc = cast(toxin,1,true), sampled_empty = cast(dry_poison,1,false), not_proc = cast(fail,1,true), missed = cast(miss,1,true);
    CHECK(proc.chance == 43 && proc.end > 0 && sampled_empty.chance == proc.chance && sampled_empty.end == 0 &&
              cursor(toxin.context()) == cursor(dry_poison.context()) && not_proc.chance == 98 && not_proc.end == 0 &&
              missed.accuracy == 98 && missed.chance == -1 && missed.end == 0,
          "true Poison condition comes after lottery, while real chance failure and natural accuracy miss remain separate");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual source and derived abnormal stage reach identical legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(para(replay),first.end,"572 clone retains the actual source-gated derived Paralysis timer");
    parked.matches(replay,"actual derived timer, source history, HP and sequence survive true admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::Skip,0,Action::ChoosePet,1);
    CHECK(other.on_stage[kFoe] == 1 && para(other) == 0,"genuine reserve never inherits the previous target's derived status");
    attempt(*sibling,false);
    const Exact alternate(other);
    for (bool blocked : {true,false}) {
        const Exact before(direct.context());
        attempt(*fork,blocked);
        before.matches(direct.context(),"actual derived timer and expiry cannot advance independent continuation");
        attempt(direct,blocked);
        Exact(direct.context()).matches(replay,"actual HP, PP, timing buckets, levels, raw timers, RNG and tape agree");
        parked.matches(root,"real continued status cannot advance the original legal decision");
        alternate.matches(other,"actual reserve red remains isolated on its own alternative decision");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
