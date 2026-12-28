// Real 23245 retains its anomaly ward with 516; real half-max pink and a
// normal hit establish the strict half-HP boundary through actual battle.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 7200, kAttack = 0;
constexpr int kFull = 23245, kOther = 23276, kHalf = 28849, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kFull,kOther,kBasic,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"native low-HP stage caster",moves,200,220,kMax);
    const auto reserve = scenario::make_pet(1,"fresh fully healthy replacement",moves,200,220,kMax);
    const auto foe = scenario::make_pet(2,"real half and red source",{kHalf,kBasic,kBasic,kBasic,kBasic},150,180,7600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual actions reach one next decision");
}

void chip(Source& game,bool half) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[half ? 0 : 1];
    if (half) {
        check_native(move,28,{2});
        CHECK(move.id == kHalf && move.maxPP == 2 && move.must_hit && move.priority == 1 && move.carryEffects.empty(),
              "complete true pure half-max-percent carrier is intact");
    } else CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty(),"real normal follow-up is unmodified");
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (!half) witness.next();
    turn(game,Action::Skip,0,Action::SelectSkill,half ? 0 : 1);
    const int actual = hp-pet(ctx,kOwner).hp();
    CHECK(pp-move.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              actual > 0 && (half ? actual == kMax/2 : actual == ctx.ws.raw_attack_damage[kFoe]),
          "the exact half boundary and lower HP come from true damage and finite PP");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
               e.damage_kind == int(half ? DamageKind::PERCENT_VALUE : DamageKind::NORMAL) && e.amount == actual;
    }),1,"true incoming red or pure pink is accounted by its original landed event");
}

std::array<int,6> cast(auto& game,int slot,bool low) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& list = move.effectBranches().at(SkillExecResult::HIT);
    const std::array<int,6> covered = slot == 0 ? std::array{1,0,1,1,1,0} : std::array{1,0,1,0,1,0};
    if (slot == 0) {
        const auto& ward = list[0].effect;
        const auto& boost = list[1].effect;
        CHECK(move.id == kFull && list.size() == 2 && ward.id == 48 && boost.id == 516 &&
                  EffectFactory::is_clone_audited(ward) && EffectFactory::is_clone_audited(boost) &&
                  ward.args.owned_int_args == std::vector({kOwner,kFoe,5}) &&
                  boost.args.owned_int_args == std::vector({kOwner,kFoe,1,1,0,1,1,0,2}),
              "complete original anomaly ward and full low-HP raw-slot flags stay together");
    } else check_native(move,516,{1,1,0,0,1,0,2});
    CHECK(move.id == (slot == 0 ? kFull : kOther) && move.type == SkillType::Attribute && move.maxPP == 5 &&
              move.must_hit && move.accuracy == 100 && move.priority == 0 && move.carryEffects.empty() &&
              (pet(ctx,kOwner).hp() < kMax/2) == low,"actual strict live half-HP comparison with original stats and PP");
    const auto before = std::to_array(ctx.ability_levels[kOwner]);
    const int pp = move.pp, hp = pet(ctx,kOwner).hp();
    const auto rng = cursor(ctx);
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,slot,Action::Skip,0);
    CHECK(pp-move.pp == 1 && hp == pet(ctx,kOwner).hp() && rng == cursor(ctx),"real Attribute neither draws RNG nor heals and consumes original finite PP");
    std::array<int,6> result{};
    for (int stat=0; stat<6; ++stat) {
        const int delta = covered[stat]*(low ? 2 : 1);
        result[stat] = ctx.ability_levels[kOwner][stat];
        CHECK_EQ(result[stat],before[stat]+delta,"original 516 updates exactly its real mapped raw slots");
        CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == stat && e.level_delta == delta;
        }),int(delta != 0),"active stat changes land in the original stage ledger");
    }
    if (slot == 0) CHECK(ctx.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT),
                         "native full carrier still actually grants its companion ward");
    return result;
}

int strike(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    SbsRng witness(ctx.rng());
    witness.next();
    turn(game,Action::SelectSkill,2,Action::Skip,0);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(move.id == kBasic && pp-move.pp == 1 && red > 0 && red == ctx.ws.raw_attack_damage[kOwner] &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"real physical follow-up uses the current Attack level and finite PP");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), high(fixture(),1234u), exact(fixture(),1234u), other_pattern(fixture(),1234u);
    for (auto* g : {&mother,&direct,&exact}) chip(*g,true);
    for (auto* g : {&mother,&direct,&high}) chip(*g,false);
    CHECK(pet(exact.context(),kOwner).hp() == kMax/2,"live pink creates the exact equality boundary without manual HP assignment");
    const auto low = cast(mother,0,true), ref = cast(direct,0,true), boundary = cast(exact,0,false), normal = cast(high,0,false);
    const auto other_levels = cast(other_pattern,1,false);
    CHECK(low == ref && boundary == normal && low[kAttack] == 2 && normal[kAttack] == 1 && other_levels[3] == 0 &&
              cursor(mother.context()) == cursor(high.context()),"real half equality stays in single tier and alternative flags have a distinct output");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"separate true low-HP cast makes identical original doubled stages");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][kAttack],2,"516 clone retains the original low-HP doubled Attack level");
    parked.matches(replay,"authentic doubled levels and native companion ward retained by the admitted clone");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1,Action::Skip,0);
    CHECK(other.on_stage[kOwner] == 1 && pet(other,kOwner).hp() == kMax && other.ability_levels[kOwner][kAttack] == 0 &&
              other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp(),"real replacement has fresh HP and stages without touching the low member");
    cast(*sibling,1,false);
    const int alternate_red = strike(*sibling);
    CHECK_EQ(alternate_red,strike(high),"actual different healthy replacement follows the natural +1 damage path");
    const Exact alternate(other);
    for (int i=0; i<2; ++i) {
        const Exact before(direct.context());
        const int actual = strike(*fork);
        if (i == 0) CHECK(actual > alternate_red && cursor(replay) == cursor(other),"true same variance converts doubled Attack into higher landed red");
        before.matches(direct.context(),"advancing copy cannot advance the live independent battle");
        const int expected = strike(direct);
        CHECK_EQ(actual,expected,"same natural draw gives the same actual red after clone");
        Exact(direct.context()).matches(replay,"real HP, PP, stages, raw timers, buckets, RNG and full tape agree");
        parked.matches(root,"later red damage does not alter original doubled-stage source");
        alternate.matches(other,"genuine differently staged replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
