// Full popular 33751 uses its original 572 before 1084. Actual fixed, red,
// periodic true damage and derived Sleep are distinct parts of the real turn.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 8000, kTick = kMax/8;
constexpr int kFull = 33751, kPhysical = 30323, kSpecial = 31018, kFire = 30965, kBasic = 10037;
constexpr int kBurn = int(AbnormalStatusId::Burn), kSleep = int(AbnormalStatusId::Sleep);

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"real conditional fixed caster",{kFull,kPhysical,kSpecial,kFire,kBasic},220,220,7000);
    const auto party = std::array{kBasic,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"real Burn and Sleep target",party,140,180,kMax);
    const auto reserve = scenario::make_pet(2,"actual healthy target replacement",party,140,180,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int event_amount(const BattleContext& ctx,std::size_t from,int actor,int target,DamageKind kind) {
    int found = 0, amount = 0;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == actor && e.target == target && e.damage_kind == int(kind)) {
            ++found;
            amount += e.amount;
        }
        return false;
    });
    CHECK(found <= 1,"every original physical portion has at most one matching real damage event");
    return amount;
}

void burn(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[3];
    check_native(move,756,{100,kBurn});
    CHECK(move.id == kFire && move.maxPP == 5 && move.accuracy == 95 && !move.must_hit && move.priority == 0,
          "actual unmodified true Burn applier has finite PP and natural accuracy");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    CHECK(witness.next()%100 < 95,"original Burn skill lands naturally");
    witness.next();
    submit(game,kOwner,Action::SelectSkill,3);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && ctx.get_abnormal_status_end_round(kFoe,kBurn) == round+2 &&
              ctx.has_active_abnormal_status(kFoe,kBurn) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              hp-pet(ctx,kFoe).hp() == ctx.ws.raw_attack_damage[kOwner]+kTick &&
              event_amount(ctx,from,kFoe,kFoe,DamageKind::TRUE_DMG) == kTick,"genuine earlier attack provides real Burn plus original periodic self-attribution");
}

struct Hit { int ticket,red,fixed,periodic; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool doubled,bool burn_live,bool swap=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const int base = std::array{200,250,300}[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == 572 && hit[1].effect.id == 1084 &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect) &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,kBurn,100,kSleep}) &&
                  hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,base}),
              "actual popular carrier keeps native 572 before 1084 with all its original arguments");
    } else check_native(move,1084,{base});
    CHECK(move.id == (std::array{kFull,kPhysical,kSpecial}[slot]) && move.type == (slot == 1 ? SkillType::Physical : SkillType::Special) &&
              move.power == (slot == 0 ? 85 : 150) && move.accuracy == 95 && !move.must_hit &&
              move.priority == (slot == 0 ? 3 : 0) && move.maxPP == (slot == 0 ? 20 : 5) && move.carryEffects.empty(),
          "all genuine carriers keep finite PP, base priority, natural accuracy, and both damage categories");
    const int round = ctx.roundCount, hp = target.hp(), old_hp = old.hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = witness.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"natural original accuracy decides whether the clauses fire");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int fixed = event_amount(ctx,from,kOwner,kFoe,DamageKind::FIXED);
    const int red = ctx.ws.raw_attack_damage[kOwner], periodic = event_amount(ctx,from,kFoe,kFoe,DamageKind::TRUE_DMG);
    CHECK_EQ(fixed,miss ? 0 : base*(doubled ? 2 : 1),"real original fixed portion doubles only when the actual target has status");
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && (red > 0) == !miss && hp-target.hp() == red+fixed+periodic &&
              periodic == (burn_live ? kTick : 0) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual original red, fixed and independently attributed periodic true damage pay distinct amounts with original RNG");
    if (slot == 0) CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kSleep;
    }),int(burn_live && !miss),"complete popular carrier's native derivation places original Sleep only on actually burned target");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp && !ctx.has_any_active_abnormal_status(kFoe),
                    "true clean replacement receives only its own base fixed amount without prior raw timers");
    std::cout << "1084: round=" << round << " move=" << move.id << " ticket=" << ticket << " red=" << red
              << " fixed=" << fixed << " periodic=" << periodic << std::endl;
    return {ticket,red,fixed,periodic};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), swapped(fixture(),1234u), special(fixture(),1234u), missed(fixture(),14u);
    for (auto* g : {&mother,&direct,&swapped,&special}) burn(*g);
    const auto first = cast(mother,0,true,true), ref = cast(direct,0,true,true), base = cast(swapped,0,false,false,true);
    const auto extra = cast(special,2,true,true), miss = cast(missed,0,false,false,false,true);
    CHECK(first == ref && base.ticket == first.ticket && base.red == first.red && first.fixed == 400 && base.fixed == 200 &&
              extra.fixed == 600 && miss.ticket == 98 && miss.fixed == 0,"true original same-variance hit isolates actual doubled fixed from HP tick, alternate carrier and natural miss");
    const auto& root = mother.context();
    const int actual_hp = pet(root,kFoe).hp();
    CHECK(root.has_active_abnormal_status(kFoe,kSleep) && !root.has_active_abnormal_status(kFoe,kBurn),
          "real Burn has expired but the full original carrier's derived Sleep is active at the clone decision");
    const Exact parked(root);
    parked.matches(direct.context(),"true independent native full carrier repeats original doubled HP debit and Sleep");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),actual_hp,"1084 clone retains the actual status-doubled fixed HP debit");
    parked.matches(replay,"real fixed HP, prior RNG and native Sleep are preserved together");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    cast(*sibling,2,false,false,true);
    const Exact alternate(other);
    for (bool asleep : {true,false}) {
        const Exact before(direct.context());
        CHECK(replay.has_active_abnormal_status(kFoe,kSleep) == asleep,"real copied selection retains Sleep until the genuine next attack wakes the target");
        const auto actual = cast(*fork,1,false,false);
        CHECK(actual.fixed == 250 && replay.get_abnormal_status_end_round(kFoe,kSleep) == 0,
              "actual attack wakes Sleep before the original native fixed bonus reads status; both waking and later hits pay base fixed");
        before.matches(direct.context(),"actual copied native damage cannot advance independent control");
        const auto expected = cast(direct,1,false,false);
        CHECK(actual == expected,"true independent attack reproduces actual physical and fixed HP debits");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, buckets, RNG and full tape match");
        parked.matches(root,"copied real fixed and expiry leave original source untouched");
        alternate.matches(other,"genuine different replacement and skill remain isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
