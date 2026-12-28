// Whole popular 30510 clears a real boost and preserves native direct HP drain.
// Its direct loss is distinct from red, pink events and independent heal blocking.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 7000, kFull = 30510, kBig = 19556, kWound = 28849;
constexpr int kBoost = 20010, kBlock = 27621, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kFull,kBig,kBasic,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual direct-drain caster",party,205,220,kMax);
    const auto reserve = scenario::make_pet(1,"actual full HP reserve",party,205,220,kMax);
    const auto foe = scenario::make_pet(2,"actual positive stage and heal block source",{kBoost,kWound,kBlock,kBasic,kBasic},150,180,11000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void setup(Source& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    if (slot == 0) check_native(move,4,{0,100,2});
    else if (slot == 1) check_native(move,28,{2});
    else check_native(move,679,{2});
    CHECK(move.id == (std::array{kBoost,kWound,kBlock}[slot]) && move.must_hit == (slot != 2),
          "genuine actual boost, wound and healer ward use original native skills, not injected state");
    const int pp = move.pp, hp = pet(ctx,kOwner).hp(), round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    if (slot == 2) CHECK(witness.next()%100 < move.accuracy,"authentic sealed-heal carrier must land naturally");
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && hp-pet(ctx,kOwner).hp() == (slot == 1 ? kMax/2 : 0) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"true setup advances actual round, PP, damage and RNG only as originally required");
    if (slot == 0) CHECK_EQ(ctx.ability_levels[kFoe][0],2,"real setup creates genuine +2 opponent stage");
    if (slot == 2) CHECK(ctx.is_immune(kOwner,ImmunityType::HEAL_BLOCK,State::BATTLE_FIRST_SKILL_EFFECT),
                         "real distinct earlier 679 grants an active native heal block");
}

struct Hit { int ticket,red,drain,healed; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool blocked=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int amount = slot == 0 ? 100 : slot == 1 ? 250 : 0;
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == 33 && hit[1].effect.id == 870 &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect) &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,100}),
              "complete genuine popular original carrier preserves actual clear and separate drain in production order");
    } else if (slot == 1) check_native(move,870,{250});
    else CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"genuine neutral follow-up has no drain");
    if (slot < 2) CHECK(move.id == (slot == 0 ? kFull : kBig) && move.type == SkillType::Special &&
                         move.power == (slot == 0 ? 85 : 130) && move.accuracy == (slot == 0 ? 100 : 95) &&
                         move.priority == (slot == 0 ? 3 : 0) && move.maxPP == (slot == 0 ? 10 : 5) && !move.must_hit && move.carryEffects.empty(),
                         "both complete original carriers use finite PP and unmodified real accuracy and priority");
    const int round = ctx.roundCount, self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp;
    const bool clears = slot == 0 && !miss && ctx.ability_levels[kFoe][0] > 0;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = move.must_hit ? -1 : witness.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"original real attack accuracy governs actual direct drain and red");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner], drain = target-pet(ctx,kFoe).hp()-red, heal = pet(ctx,kOwner).hp()-self;
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && (red > 0) == !miss && drain == (miss ? 0 : amount) &&
              heal == (blocked ? 0 : std::min(kMax-self,drain)) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual native direct HP subtraction stays distinct from the separate original normal red and heal cap");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),int(!miss),"real native normal red is recorded independently of the direct debit");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind != int(DamageKind::NORMAL);
    }),0,"original drain is not emitted as a second damage event or pink damage");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == heal;
    }),int(heal > 0),"actual native restoration obeys true full HP and actual separate heal block");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 0;
    }),int(clears),"full real carrier performs successful original stat clear separately from drain");
    std::cout << "870: round=" << round << " red=" << red << " direct=" << drain << " healed=" << heal << std::endl;
    return {ticket,red,drain,heal};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), full(fixture(),1234u), block(fixture(),1234u), missed(fixture(),14u);
    for (auto* g : {&mother,&direct}) {
        setup(*g,0);
        setup(*g,1);
    }
    setup(block,1);
    setup(block,2);
    const auto first = cast(mother,0), ref = cast(direct,0), healthy = cast(full,1), barred = cast(block,1,true), miss = cast(missed,1,false,true);
    CHECK(first == ref && first.drain == 100 && first.healed == 100 && healthy.drain == 250 && healthy.healed == 0 &&
              barred.drain == 250 && barred.healed == 0 && miss.ticket == 98 && miss.drain == 0,
          "genuine separate drain survives full and blocked healing but not real natural miss");
    const auto& root = mother.context();
    const int target_hp = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"independent full original clear and drain reaches identical actual HP and stage decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),target_hp,"870 clone retains the original actual direct target HP debit");
    parked.matches(replay,"actual direct loss, real red and cloned restored HP survive admission together");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp() && cursor(other) == cursor(root),
          "true full HP substitute leaves original wounded caster at original HP without RNG consumption");
    const auto alternate_hit = cast(*sibling,1);
    const Exact alternate(other);
    for (int slot : {1,2}) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,slot);
        if (slot == 1) CHECK(actual.red == alternate_hit.red && actual.ticket == alternate_hit.ticket && actual.drain == alternate_hit.drain &&
                              actual.healed == 250 && alternate_hit.healed == 0,"same real debit and damage give normal wounded clone heal but no true full replacement heal");
        before.matches(direct.context(),"actual cloned attack and drain never advance native independent choice");
        const auto expected = cast(direct,slot);
        CHECK(actual == expected,"genuine different original attack proceeds identically in independent continuation");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, timing buckets, RNG and complete tape agree");
        parked.matches(root,"actual cloned new attacks cannot revise original direct HP debit");
        alternate.matches(other,"actual full replacement remains independently isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
