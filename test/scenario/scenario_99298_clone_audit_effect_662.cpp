// Actual 27891 protects against a genuine new_se 2122 instant kill, not
// ordinary critical red. Complete popular 32929 retains both other clauses.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 662, kSolo = 27891, kFull = 32929, kAttack = 31182;
constexpr int kBasic = 10037, kCritical = 21960, kBleed = int(AbnormalStatusId::Bleed), kMax = 7000;
constexpr int kTraitId = 2122;

std::array<SeerRobot,2> fixture() {
    const auto record = official_data::OfficialDataStore::instance().repository().load_common_trait(kTraitId);
    CHECK(record && record->id == kTraitId && record->effect_id == 151 && record->star_level == 5 &&
              record->args == std::vector({30,0}),"instant-kill trait is the unchanged real new_se record, never a forced or edited chance");
    const CommonTrait trait{record->id,record->effect_id,record->description,record->star_level,record->intro,record->args};
    const auto party = std::array{kSolo,kFull,kAttack,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual instant-kill ward holder",party,200,220,kMax);
    const auto reserve = scenario::make_pet(1,"genuine fresh wardless replacement",party,200,220,kMax);
    const auto foe = scenario::make_pet(2,"real database instant-kill bearer",{kBasic,kCritical,kBasic,kBasic,kBasic},150,180,8300,{},trait);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int grant(const BattleContext& ctx,int start,int duration) {
    int handle = -1;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != kEffect || ctx.rule_center_.is_expired(t,ctx.roundCount)) continue;
        CHECK(handle < 0 && t.category == RuleCategory::IMMUNE && t.subtype == int(ImmunityType::INSTANT_KILL) &&
                  t.source_owner == kOwner && t.target == kOwner && t.scope == EffectScope::ON_STAGE && t.remaining_counts == 0 &&
                  t.remaining_rounds == duration && t.register_round == start && !t.condition && t.source_id > 0,
              "real original 662 is a stage-local absolute window for instant kill only");
        handle = t.source_id;
    }
    return handle;
}

void open(Source& game,int slot,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int duration = slot == 2 ? 3 : 2;
    if (slot == 1) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        const auto ids = std::array{1138,kEffect,761};
        const auto args = std::array{std::vector{kOwner,kFoe,50,7,100,16},std::vector{kOwner,kFoe,2},std::vector{kOwner,kFoe,2,50}};
        CHECK(hit.size() == ids.size(),"authentic popular original attack retains its two other native clauses");
        for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                             EffectFactory::is_clone_audited(hit[i].effect),"actual native winners, precise argument order and whole companion routes are kept");
    } else check_native(move,kEffect,{duration});
    CHECK(move.id == (std::array{kSolo,kFull,kAttack}[slot]) && move.type == (slot == 0 ? SkillType::Attribute : SkillType::Special) &&
              move.accuracy == (slot == 1 ? 97 : 95) && !move.must_hit && move.priority == (slot == 1 ? 3 : 0) &&
              move.maxPP == (slot == 1 ? 20 : 10) && move.carryEffects.empty(),"original natural hit, finite PP and categories are intact");
    const int pp = move.pp, round = ctx.roundCount, hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    CHECK((witness.next()%100 >= move.accuracy) == miss,"real original natural accuracy remains unmodified");
    if (!miss && slot != 0) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    const int bleed = count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == 80;
    });
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              (red > 0) == (slot != 0 && !miss) && hp-pet(ctx,kFoe).hp() == red+80*bleed &&
              (grant(ctx,round,duration) > 0) == !miss,"authentic hit registers exactly the native duration and pays original PP and natural dice");
    if (slot == 1 && !miss) CHECK(ctx.has_active_abnormal_status(kFoe,kBleed) && bleed == 1 && ctx.heal_mod_pct[kFoe] == -50,
                                 "full original popular hit retains the actual 1138 no-break Bleed and 761 heal-reduction companion");
}

void critical_is_not_zero(Source& game) {
    const auto& ctx = game.context();
    const auto& arm = pet(ctx,kFoe).skills[1];
    check_native(arm,58,{2});
    CHECK(arm.id == kCritical && arm.must_hit,"genuine companion 58 creates a real critical without editing trait or move odds");
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    const int hp = pet(ctx,kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next();
    CHECK(witness.next()%1000 >= 30 && grant(ctx,0,3) > 0,"true 662 is still active while the natural trait roll will not proc");
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,0);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kFoe];
    CHECK(red > 0 && hp-pet(ctx,kOwner).hp() == red && ctx.crit_happened[kFoe] &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual ordinary critical red lands through original limit-only instant-kill immunity");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_HP_TO_ZERO; }),0,
             "the native true critical is not itself an instant kill");
}

struct Hit { int ticket,red; bool operator==(const Hit&) const = default; };

Hit incoming(auto& game,bool blocked,bool swap=false) {
    const auto& ctx = game.context();
    const auto& old = pet(ctx,kOwner);
    const auto& target = swap ? ctx.seerRobot[kOwner].elfPets[1] : old;
    const auto& move = pet(ctx,kFoe).skills[0];
    const int pp = move.pp, hp = target.hp(), old_hp = old.hp(), round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    const auto trait = ctx.effective_common_trait(kFoe,TraitKind::InstantKill);
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty() && trait &&
              trait->args[0] == 30 && !trait->proc_forced,"actual original attack uses the official unforced 30-per-mille instant kill trait");
    SbsRng witness(ctx.rng());
    witness.next();
    const int ticket = witness.next()%1000;
    CHECK(ticket < 30,"this fixed ordinary seed naturally triggers the genuine trait, never forcing a draw");
    const int slot = swap ? 1 : ctx.on_stage[kOwner];
    submit(game,kOwner,swap ? Action::ChoosePet : Action::Skip,int(swap));
    submit(game,kFoe,Action::SelectSkill);
    const int red = ctx.ws.raw_attack_damage[kFoe];
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HP_TO_ZERO && e.actor == kFoe && e.target == kOwner && e.blocked == blocked && e.amount == hp-red;
    }),1,"662 copied actual immunity blocks the native instant-kill event but not its underlying red");
    CHECK(red > 0 && hp > red && pp-move.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "positive ordinary red pays original finite PP and natural original proc roll before the real zero check");
    if (blocked) {
        fresh_decision(ctx);
        CHECK(ctx.roundCount == round+1 && target.hp() == hp-red,"live instant-kill immune target still loses actual normal red only");
    } else {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && !ctx.finish_flag &&
                  target.hp() == 0 && ctx.last_damage_actor[kOwner][slot] == kFoe,
              "unprotected actual native instant kill reaches genuine death replacement input and live kill attribution");
        const int replacement = 1-slot;
        submit(game,kOwner,Action::ChoosePet,replacement);
        fresh_decision(ctx);
        CHECK(ctx.on_stage[kOwner] == replacement && target.hp() == 0 &&
                  (swap ? pet(ctx,kOwner).hp() == old_hp : pet(ctx,kOwner).hp() == kMax),
              "real forced replacement advances either the original healthy reserve or the still unchanged former ward holder");
    }
    std::cout << "662: round=" << round << " real ticket=" << ticket << " red=" << red << " blocked=" << blocked << std::endl;
    return {ticket,red};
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
    Source mother(fixture(),907u), direct(fixture(),907u), popular(fixture(),1234u), attack(fixture(),1234u), missed(fixture(),14u);
    open(mother,0);
    open(direct,0);
    open(popular,1);
    open(attack,2);
    critical_is_not_zero(attack);
    open(missed,0,true);
    const auto& root = mother.context();
    const int handle = grant(root,0,2);
    CHECK(handle > 0 && grant(direct.context(),0,2) == handle,"actual standalone native protection is a genuine exact instant-kill ticket");
    const Exact parked(root);
    parked.matches(direct.context(),"genuine independent original protection decisions agree exactly");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(grant(replay,0,2),handle,"successful copy retains exact native immutable immunity ticket");
    parked.matches(replay,"actual ticket and complete original history survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto alternative = incoming(*sibling,false,true);
    CHECK(alternative.ticket == 16 && grant(other,0,2) < 0,"real freshly switched target loses original ticket and naturally dies to same proc");
    const Exact alternate(other);
    for (bool active : {true,false}) {
        const Exact before(direct.context());
        CHECK((grant(replay,0,2) == handle) == active,"legal decisions exhibit exact original instant kill window expiry");
        const auto actual = incoming(*fork,active);
        CHECK(actual.ticket == (active ? 16 : 9) && (!active || actual == alternative),
              "fixed natural source first triggers an immune instant kill and later triggers a real death after expiry");
        before.matches(direct.context(),"actual cloned proc and death replacement do not advance direct play");
        const auto expected = incoming(direct,active);
        CHECK(actual == expected,"real original immune and genuine expired death paths reproduce exactly");
        Exact(direct.context()).matches(replay,"real HP, PP, stages, raw timers, rule tickets, RNG and complete tape match");
        parked.matches(root,"copied native consumed outcome never alters original source decision");
        alternate.matches(other,"different genuine forced replacement branch remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
