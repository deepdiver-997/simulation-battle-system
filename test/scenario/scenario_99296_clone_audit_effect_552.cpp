// Full popular 30954 keeps 1002 native state and its independent 1048 red AMP.
// The production registration winner is j_status_gate_output; its original
// 552 chance and fixed damage are separate from the real Burn period.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 8000, kTick = kMax/8, kBurn = int(AbnormalStatusId::Burn);
constexpr int kFull = 30954, kChance = 15249, kSpecial = 19684, kFire = 30965, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual chance-fixed caster",{kFull,kChance,kSpecial,kFire,kBasic},220,220,6900);
    const auto moves = std::array{kBasic,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"actually burned target",moves,140,180,kMax);
    const auto reserve = scenario::make_pet(2,"genuine healthy replacement",moves,140,180,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int damage(const BattleContext& ctx,std::size_t from,int actor,int target,DamageKind kind) {
    int amount = 0, found = 0;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == actor && e.target == target && e.damage_kind == int(kind)) {
            amount += e.amount;
            ++found;
        }
        return false;
    });
    CHECK(found <= 1,"each actual native clause has its own distinct damage ledger entry");
    return amount;
}

void burn(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[3];
    check_native(move,756,{100,kBurn});
    CHECK(move.id == kFire && move.maxPP == 5 && move.accuracy == 95 && !move.must_hit,"complete native Burn source uses actual fixed duration and natural hit");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    CHECK(witness.next()%100 < 95,"genuine preceding Burn attack lands naturally");
    witness.next();
    submit(game,kOwner,Action::SelectSkill,3);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              ctx.has_active_abnormal_status(kFoe,kBurn) && ctx.get_abnormal_status_end_round(kFoe,kBurn) == round+2 &&
              hp-pet(ctx,kFoe).hp() == ctx.ws.raw_attack_damage[kOwner]+kTick && damage(ctx,from,kFoe,kFoe,DamageKind::TRUE_DMG) == kTick,
          "genuine prior true Burn timer and independently attributed period are not injected as fixture state");
}

struct Hit { int hit,gate,base,red,fixed,tick; bool operator==(const Hit&) const = default; };

Hit attack(auto& game,int slot,bool burned,bool swap=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const int chance = slot == 1 ? 30 : 100;
    const int value = std::array{350,200,300}[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        const auto ids = std::array{1002,1048,552};
        const auto args = std::array{std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,100},std::vector{kOwner,kFoe,100,350}};
        CHECK(hit.size() == ids.size(),"whole popular actual carrier retains all three native clauses");
        for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                             EffectFactory::is_clone_audited(hit[i].effect),"exact original control, red AMP and chance-fixed functions stay in order");
    } else check_native(move,552,{chance,value});
    CHECK(move.id == (std::array{kFull,kChance,kSpecial}[slot]) && move.type == (slot == 2 ? SkillType::Special : SkillType::Physical) &&
              move.power == 150 && move.maxPP == 5 && move.priority == 0 && move.accuracy == 95 &&
              move.must_hit == (slot == 0) && move.carryEffects.empty(),"authentic carriers keep their finite PP and native unforced or guaranteed hit flags");
    const int round = ctx.roundCount, hp = target.hp(), old_hp = old.hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = move.must_hit ? -1 : witness.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"original natural hit gate is not overridden");
    const int gate = burned && !miss && chance < 100 ? witness.next()%100 : -1;
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int fixed = damage(ctx,from,kOwner,kFoe,DamageKind::FIXED), red = damage(ctx,from,kOwner,kFoe,DamageKind::NORMAL);
    const int tick = damage(ctx,from,kFoe,kFoe,DamageKind::TRUE_DMG), base = ctx.ws.guard_detect_damage[kFoe];
    const int expected = burned && !miss && (chance == 100 || gate < chance) ? value : 0;
    CHECK_EQ(fixed,expected,"real genuine 552 chance-fixed gates status first, actual ability chance second");
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && ctx.ws.raw_attack_damage[kOwner] == base &&
              ctx.ws.damage_add_extra_mul[kOwner][0] == (slot == 0 && burned ? 100 : 0) && red == base*(slot == 0 && burned ? 2 : 1) &&
              hp-target.hp() == red+fixed+tick && tick == (burned ? kTick : 0) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "separate actual companion AMP, fixed damage and real self-attributed status tick all reconcile original HP and RNG");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp && !ctx.has_any_active_abnormal_status(kFoe),
                    "true healthy replacement neither spends old status chance draw nor receives old periodic damage");
    std::cout << "552: move=" << move.id << " ticket=" << ticket << " gate=" << gate << " base=" << base << " red=" << red
              << " fixed=" << fixed << " tick=" << tick << std::endl;
    return {ticket,gate,base,red,fixed,tick};
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round,label << ": raw timers differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), healthy(fixture(),1234u), proc(fixture(),1234u),
        fail(fixture(),4u), gate_skipped(fixture(),1234u), missed(fixture(),14u);
    for (auto* g : {&mother,&direct,&healthy,&proc,&fail,&gate_skipped}) burn(*g);
    const auto first = attack(mother,0,true), ref = attack(direct,0,true), base = attack(healthy,0,false,true);
    const auto passed = attack(proc,1,true), rejected = attack(fail,1,true), skipped = attack(gate_skipped,1,false,true),
        miss = attack(missed,1,false,false,true);
    CHECK(first == ref && first.fixed == 350 && first.base == base.base && first.red == 2*base.red && base.fixed == 0 &&
              passed.gate == 17 && passed.fixed == 200 && rejected.gate == 85 && rejected.fixed == 0 &&
              skipped.hit == passed.hit && skipped.gate == -1 && miss.hit == 98 && miss.red == 0,
          "real positive, natural failed chance, healthy no-draw gate and genuine miss all follow the existing original winner");
    const auto& root = mother.context();
    const int actual_hp = pet(root,kFoe).hp();
    const Exact parked(root);
    CHECK(parked.base.integers.size() == 1 && parked.base.integers.begin()->second == 1,"real 1002 companion creates its original typed arm, not mocked storage");
    parked.matches(direct.context(),"separate real whole-carrier action reaches identical fixed, amplified red and native arm state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),actual_hp,"552 clone retains the actual native status-gated fixed HP debit");
    parked.matches(replay,"actual original damages, native typed arm, RNG, stages and preexisting timer history survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    attack(*sibling,1,false,true);
    const Exact alternate(other);
    for (bool active : {false,true}) {
        if (active) {
            burn(*fork);
            burn(direct);
        }
        const Exact before(direct.context());
        const auto actual = attack(*fork,2,active);
        CHECK_EQ(actual.fixed,active ? 300 : 0,"actual status expiry and real later fresh Burn discriminate the alternate fixed carrier");
        before.matches(direct.context(),"actual copied fixed and red cannot advance independent play");
        const auto expected = attack(direct,2,active);
        CHECK(actual == expected,"independent true status chase agrees on each real damage category");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, typed storage, timing buckets, RNG and tape agree");
        parked.matches(root,"later real damage cannot revise the original fixed HP history");
        alternate.matches(other,"actual different target remains an isolated live outcome");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
