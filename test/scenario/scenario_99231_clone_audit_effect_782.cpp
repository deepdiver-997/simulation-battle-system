// Real 33753 and 34374 preserve distinct 782 ledgers and a shared last
// declaration. Follow actual Burn / Poison application, misses and the cap.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kBurnMove = 33753, kPoisonMove = 34374, kBasic = 10037;
constexpr int kChance = 990548300, kUses = 990578200;
constexpr int kBurn = int(AbnormalStatusId::Burn), kPoison = int(AbnormalStatusId::Poison);
constexpr unsigned kSeed = 3u, kMiss = 14u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"rising chance caster",{kBurnMove,kPoisonMove,kBasic,kBasic,kBasic},200,150,6600);
    const auto foe = scenario::make_pet(2,"rising chance target",{kBasic,kBasic,kBasic,kBasic,kBasic},140,140,36000);
    const auto reserve = scenario::make_pet(3,"rising chance reserve",{kBasic,kBasic,kBasic,kBasic,kBasic},140,140,36000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx,int anomaly) { return ctx.abnormal_status_end_round[kFoe][anomaly]; }

struct Hit {
    bool lands, applied;
    int accuracy, roll, chance, red;
    bool operator==(const Hit&) const = default;
};

Hit cast(auto& game,int slot,int prior_uses,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int anomaly = slot == 0 ? kBurn : kPoison;
    check_native(move,782,{50,anomaly,10,100});
    CHECK(move.id == (slot == 0 ? kBurnMove : kPoisonMove) && move.power == 130 &&
              move.type == (slot == 0 ? SkillType::Special : SkillType::Physical) &&
              move.accuracy == (slot == 0 ? 97 : 95) && !move.must_hit && move.priority == 0 && move.maxPP == 10 &&
              move.critical_strike_rate == 0.0f && move.carryEffects.empty() && move.effectBranches().size() == 1,
          "keep each authentic carrier's natural accuracy, damage type, original clause and finite PP");
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount, pp = move.pp;
    const auto prior_chance = battle_int_slot(ctx,kChance);
    const auto other_uses = battle_int_slot(ctx,kUses+(slot == 0 ? kPoisonMove : kBurnMove));
    SbsRng witness(ctx.rng());
    const int accuracy = witness.next()%100;
    const bool lands = accuracy < move.accuracy;
    const int chance = std::min(50+prior_uses*10,100);
    const int roll = lands && chance < 100 ? witness.next()%100 : -1;
    const bool applied = lands && (chance == 100 || roll < chance);
    if (lands) (void)witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,swap ? 1 : 0);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual move decision advanced exactly one round");
    if (lands) {
        CHECK(battle_int_slot(ctx,kChance) == chance,"782 clone advances the actual per-carrier chance from its copied use count");
        CHECK(battle_int_slot(ctx,kUses+move.id) == prior_uses+1,"genuine hit advances only its own typed carrier count");
    } else {
        CHECK(battle_int_slot(ctx,kChance) == prior_chance && battle_int_slot(ctx,kUses+move.id).value_or(0) == prior_uses,
              "a genuine natural miss never reaches the 782 declaration or carrier ledger");
    }
    CHECK(battle_int_slot(ctx,kUses+(slot == 0 ? kPoisonMove : kBurnMove)) == other_uses && move.pp == pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "unrelated typed ledger is untouched; only actual accuracy, declaration, and red consume RNG");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == anomaly;
    }),int(applied),"the actual application or extension matches the original native chance, separate from red");
    if (applied) CHECK_EQ(raw(ctx,anomaly),round+2,"the authentic successful declaration sets the original raw absolute timer");
    const int red = lands ? ctx.ws.raw_attack_damage[kOwner] : 0;
    CHECK(!lands || red > 0,"anomaly declaration on actual hit preserves the genuine attack damage");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),int(lands),"actual normal damage is distinct from the status and its periodic debit");
    std::cout << "782: move=" << move.id << " target=" << ctx.on_stage[kFoe] << " accuracy=" << accuracy
              << " chance=" << (lands ? chance : 0) << " roll=" << roll << " applied=" << applied
              << " raw expiry=" << raw(ctx,anomaly) << " red=" << red << std::endl;
    return {lands,applied,accuracy,roll,chance,red};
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
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), miss(fixture(),kMiss);
    const int round = mother.context().roundCount;
    const auto opening = cast(mother,0,0);
    CHECK(opening.applied && opening == cast(direct,0,0) && !cast(miss,0,0).lands,
          "known natural success, matching straight game and real initial accuracy miss");
    const auto& root = mother.context();
    CHECK(battle_int_slot(root,kUses+kBurnMove) == 1 && battle_int_slot(root,kChance) == 50 &&
              raw(root,kBurn) == round+2 && !battle_int_slot(root,kUses+kPoisonMove),
          "a real Burn and its first typed carrier ledger exist before branching");
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual hit produced matching original timer and ledger");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto different = cast(*sibling,1,0,true);
    CHECK(different.applied && different.chance == 50 && other.on_stage[kFoe] == 1 && raw(other,kBurn) == 0 &&
              battle_int_slot(other,kUses+kBurnMove) == 1 && battle_int_slot(other,kUses+kPoisonMove) == 1 &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "different real skill on an actual replacement starts its own typed ledger and Poison timer");
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(raw(replay,kBurn),round+2,"782 retains the real initial Burn timer in the copied context");
    int uses = 1;
    for (int attempt=0; attempt<8 && uses<7; ++attempt) {
        const Exact before(direct.context());
        const auto result = cast(*fork,0,uses);
        before.matches(direct.context(),"real fork cast cannot advance straight play");
        CHECK(result == cast(direct,0,uses),"matching actual declarations and sampled outcomes");
        uses += int(result.lands);
        Exact(direct.context()).matches(replay,"exact actual HP, PP, stages, tape, RNG, timer and ledger continuation");
        parked.matches(root,"continuation cannot grow the original Burn count or timer");
        alternate.matches(other,"continuation cannot touch the separately hit live replacement or Poison");
    }
    CHECK(uses == 7 && battle_int_slot(replay,kChance) == 100 && battle_int_slot(replay,kUses+kBurnMove) == 7,
          "the authentic seventh hit increases use count but cannot raise the already capped 100 percent declaration");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
