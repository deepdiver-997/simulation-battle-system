// True 23951 selects one original status; true 13553 retains its 30% gate
// and ordinary drain companion. All sampled anomalies pay their real HP debit.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kAttribute = 23951, kSpecial = 13553, kMiss = 21988, kBasic = 10037;
constexpr int kMax = 8000, kTick = kMax/8;
constexpr std::array kStatus{int(AbnormalStatusId::Burn),int(AbnormalStatusId::Frostbite),int(AbnormalStatusId::Poison)};

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual three-kind caster",{kAttribute,kSpecial,kMiss,kBasic,kBasic},150,220,7000);
    const auto party = std::array{kBasic,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"actual periodic receiver",party,240,180,kMax);
    const auto reserve = scenario::make_pet(2,"actual healthy replacement",party,240,180,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int end_of(const BattleContext& ctx,int id) { return ctx.get_abnormal_status_end_round(kFoe,id); }

int open(Source& game,int slot,bool foe_strikes,int expected_status,int expected_gate) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& foe_move = pet(ctx,kFoe).skills[0];
    const int chance = slot == 1 ? 30 : 100;
    if (slot == 1) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == 451 && hit[1].effect.id == 1 &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,30,1}) &&
                  hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe}) &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),
              "original 30 percent carrier retains random status and original drain in native order");
    } else check_native(move,451,{100,1});
    CHECK(move.id == (std::array{kAttribute,kSpecial,kMiss}[slot]) && move.type == (slot == 1 ? SkillType::Special : SkillType::Attribute) &&
              move.accuracy == (std::array{100,95,75}[slot]) && move.maxPP == (std::array{10,10,5}[slot]) &&
              move.must_hit == (slot == 0) && move.priority == 0 && move.carryEffects.empty() && foe_move.id == kBasic && foe_move.must_hit,
          "all three genuine carriers and earlier true witness preserve original natural flags and finite PP");
    const int round = ctx.roundCount, pp = move.pp, foe_pp = foe_move.pp, hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (foe_strikes) witness.next();
    const int accuracy = move.must_hit ? -1 : witness.next()%100;
    const bool hit = accuracy < move.accuracy;
    const int id = hit ? kStatus[witness.next()%3] : -1;
    const int gate = hit && chance < 100 ? witness.next()%100 : -1;
    if (hit && slot == 1) witness.next();
    const int applied = hit && (chance == 100 || gate < chance) ? id : -1;
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,foe_strikes ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && foe_pp-foe_move.pp == int(foe_strikes) &&
              hp-pet(ctx,kFoe).hp() == red && (red > 0) == (hit && slot == 1) && applied == expected_status && gate == expected_gate &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "true target selection roll and actual probability gate retain their order before red variance with original finite PP");
    for (int kind : kStatus) CHECK(ctx.has_active_abnormal_status(kFoe,kind) == (applied == kind) &&
                                        (applied != kind || end_of(ctx,kind) == round+2),
                                    "exactly the naturally sampled original anomaly receives a real two-round timer");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == applied;
    }),int(applied >= 0),"the actual chosen type has a real originating status event");
    if (slot == 1 && hit && foe_strikes) {
        const int incoming = ctx.ws.raw_attack_damage[kFoe];
        CHECK(kMax >= red && incoming > 0 && pet(ctx,kOwner).hp() == 7000-incoming+std::min(incoming,red/2),
              "full native attack's companion heals the true wound independently of the random anomaly");
    }
    std::cout << "451: id=" << move.id << " ticket=" << accuracy << " selected=" << id << " gate=" << gate << " applied=" << applied << std::endl;
    return applied;
}

int reply(auto& game,int id,bool active) {
    const auto& ctx = game.context();
    const auto& attack = pet(ctx,kFoe).skills[0];
    CHECK(ctx.has_active_abnormal_status(kFoe,id) == active && attack.id == kBasic && attack.must_hit && attack.effectBranches().empty(),
          "true affected target is about to act with its original native status and plain attack");
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx,kFoe).hp(), own_hp = pet(ctx,kOwner).hp(), pp = attack.pp, round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kFoe];
    CHECK_EQ(hp-pet(ctx,kFoe).hp(),active ? kTick : 0,"451 cloned sampled anomaly pays the actual holder's periodic true damage");
    CHECK(ctx.roundCount == round+1 && red > 0 && own_hp-pet(ctx,kOwner).hp() == red && pp-attack.pp == 1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"separate real outgoing red, finite PP and one natural draw are independent of periodic self damage");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kFoe &&
               e.damage_kind == int(DamageKind::TRUE_DMG) && e.amount == kTick;
    }),int(active),"original periodic damage belongs only to the real afflicted target");
    return red;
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
    Source mother(fixture(),3u), direct(fixture(),3u), frost(fixture(),1u), poison(fixture(),2u),
        proc(fixture(),3u), failed(fixture(),65u), missed(fixture(),14u);
    const int id = open(mother,0,true,kStatus[0],-1);
    open(direct,0,true,kStatus[0],-1);
    open(frost,0,true,kStatus[1],-1);
    open(poison,0,true,kStatus[2],-1);
    reply(frost,kStatus[1],true);
    reply(poison,kStatus[2],true);
    open(proc,1,true,kStatus[1],27);
    open(failed,1,false,-1,42);
    open(missed,2,false,-1,-1);
    const auto& root = mother.context();
    const int deadline = end_of(root,id);
    const Exact parked(root);
    parked.matches(direct.context(),"independent natural same-seed selection reaches an identical actual Burn checkpoint");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(end_of(replay,id),deadline,"451 clone retains sampled actual Burn and its original raw expiry");
    parked.matches(replay,"real selected timer, stages, PP and dice copied at the legal decision");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::Skip);
    submit(*sibling,kFoe,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && !other.has_active_abnormal_status(kFoe,id) && cursor(other) == cursor(root),
          "real replacement clears source target's previously sampled status without introducing a random draw");
    const int healthy_red = reply(*sibling,id,false);
    const Exact alternate(other);
    for (bool active : {true,false}) {
        const Exact before(direct.context());
        const auto actual = reply(*fork,id,active);
        if (active) CHECK(actual < healthy_red && cursor(replay) == cursor(other),"selected genuine Burn weakens actual physical reply at the same natural variance");
        before.matches(direct.context(),"genuine afflicted target's action never advances independent control");
        const auto expected = reply(direct,id,active);
        CHECK_EQ(actual,expected,"same sampled original status produces identical real physical damage");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, buckets, RNG and complete tape agree");
        parked.matches(root,"actual copy cannot advance parked sample or status expiry");
        alternate.matches(other,"true alternative target remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
