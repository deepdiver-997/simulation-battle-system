// Complete 24592 retains 48 alongside both original opponent-owned
// after-action buckets. 36650 exercises the real natural-hit alternative.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 24592, kStrike = 36650, kBasic = 10037, kAttr = 20050, kFast = 16308, kLowHit = 11041;
constexpr int kRounds = 3, kFear = int(AbnormalStatusId::Fear);
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kMove,kStrike,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"opponent-action buff caster",moves,200,220,6600);
    const auto own_reserve = scenario::make_pet(2,"opponent-action buff reserve",moves,190,220,6600);
    const auto opposing = std::array{kBasic,kAttr,kFast,kLowHit,kBasic};
    const auto foe = scenario::make_pet(3,"opponent-action buff trigger",opposing,140,180,7300);
    const auto foe_reserve = scenario::make_pet(4,"opponent-action buff alternate",opposing,130,180,7300);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,own_reserve,empty,empty,empty,empty}),SeerRobot({foe,foe_reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int active(const BattleContext& ctx,State timing) {
    int count = 0;
    for (const auto& [key,n] : ctx.skills_effects.at(timing,kFoe)) {
        if (n.source_id_ == 806 && n.valid_id_ == ctx.round_effect_valid_id[kFoe] && !n.isExpired(ctx.roundCount)) ++count;
    }
    return count;
}

void shape(const BattleContext& ctx,int start,int slot) {
    const auto& hit = pet(ctx,kOwner).skills[slot].effectBranches().at(SkillExecResult::HIT);
    const auto& cast = hit[slot == 0 ? 1 : 0].effect;
    for (auto timing : {kFirst,kSecond}) {
        CHECK_EQ(active(ctx,timing),1,"one genuine live node per original opponent-side action slot");
        for (const auto& [key,n] : ctx.skills_effects.at(timing,kFoe)) {
            if (n.source_id_ != 806) continue;
            CHECK_EQ(n.getRegisteredRound(),start,"original registered round is determined by the actual opponent-owned timing path");
            CHECK(n.owner() == kFoe && n.getTriggerState() == timing && n.getDurationRounds() == kRounds &&
                      n.scope_ == EffectScope::ON_STAGE && !n.once_,"actual original bridge is bound to the opponent epoch rather than recipient of its boost");
            const auto& e = *n.getEffect();
            CHECK((e.id == 806 && e.logic == cast.logic && e.args.owned_int_args == std::vector{kOwner,1} &&
                   e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{2} &&
                   EffectFactory::is_clone_audited(e) && !e.args.extra),"original payload explicitly names real beneficiary and amount with audited identity");
        }
    }
}

void inspect(const Skills& move,int slot) {
    if (slot == 1) {
        check_native(move,806,{3,1});
        CHECK(move.id == kStrike && move.type == SkillType::Physical && move.power == 140 && !move.must_hit && move.accuracy == 95 &&
                  move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(),"authentic alternate carrier keeps finite PP and natural accuracy");
        return;
    }
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {48,806};
    const std::array args {std::vector{kOwner,kFoe,4},std::vector{kOwner,kFoe,3,1}};
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100 &&
              move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty() && hit.size() == ids.size(),"complete original Attribute includes authentic Ancient co-ward");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && !Skills::is_parsed_unit_effect(e),"both original native clauses and layout remain intact");
    }
}

struct Red { int received,dealt; bool operator==(const Red&) const = default; };

Red play(auto& game,Action own,int slot,Action foe,int foe_slot,int grades,State applied,bool own_miss=false,bool foe_miss=false) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& enemy = pet(ctx,kFoe);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& victim = foe == Action::ChoosePet ? ctx.seerRobot[kFoe].elfPets[foe_slot] : enemy;
    const auto& move = caster.skills[slot];
    const auto& probe = enemy.skills[foe_slot];
    const int own_hp = target.hp(), their_hp = victim.hp(), pp = move.pp, opp_pp = probe.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    const int old_grade = own == Action::ChoosePet ? 0 : ctx.ability_levels[kOwner][0];
    const bool cast = own == Action::SelectSkill && slot < 2;
    const bool own_attack = own == Action::SelectSkill && slot > 0;
    const bool their_attack = foe == Action::SelectSkill && foe_slot != 1;
    const bool first_foe = their_attack && foe_slot == 2;
    if (cast) inspect(move,slot);
    if (foe == Action::SelectSkill && foe_slot == 1) check_native(probe,48,{5});
    SbsRng witness(ctx.rng());
    if (first_foe) witness.next();
    if (own_attack && !move.must_hit) CHECK((witness.next()%100 >= move.accuracy) == own_miss,"original caster accuracy is natural");
    if (own_attack && !own_miss) witness.next();
    if (their_attack && !first_foe) {
        if (!probe.must_hit) CHECK((witness.next()%100 >= probe.accuracy) == foe_miss,"actual attack attempt has natural original outcome");
        if (!foe_miss) witness.next();
    }
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    for (int stage : ctx.ability_levels[kOwner]) CHECK_EQ(stage,grades,"806 copied original opposing after-action node grants the actual six stat stages");
    const Red red{own_hp-target.hp(),their_hp-victim.hp()};
    CHECK(red.received == ctx.ws.raw_attack_damage[kFoe] && red.dealt == ctx.ws.raw_attack_damage[kOwner] &&
              (red.received > 0) == (their_attack && !foe_miss) && (red.dealt > 0) == (own_attack && !own_miss) &&
              move.pp == pp-int(own == Action::SelectSkill) && probe.pp == opp_pp-int(foe == Action::SelectSkill) &&
              ctx.roundCount == round+1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"genuine actual attack/Attribute and natural hit/PP are independent of stage grant");
    std::vector<int> stats;
    for (std::size_t i=from; i<ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.type != EventType::EVENT_STAT_CHANGED || e.target != kOwner || e.level_delta <= 0) continue;
            CHECK(e.level_delta == 1 && e.level_after == grades && sample.state == int(applied),"all actual stage grants take place in the true opponent after-action sample");
            stats.push_back(e.stat_index);
        }
    }
    CHECK((stats == (grades > old_grade ? std::vector{0,1,2,3,4,5} : std::vector<int>{})),"actual six raw stage changes only originate from the expected opponent action slot");
    std::cout << "806: round=" << round << " grades=" << grades << " received=" << red.received << " dealt=" << red.dealt << std::endl;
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), alternate_move(fixture(),1234u), low_hit(fixture(),14u), cast_miss(fixture(),14u);
    CHECK(play(mother,Action::SelectSkill,0,Action::SelectSkill,0,1,kSecond) ==
          play(direct,Action::SelectSkill,0,Action::SelectSkill,0,1,kSecond),"same complete cast and actual opponent second action grant six equal stages");
    play(alternate_move,Action::SelectSkill,1,Action::SelectSkill,2,0,kFirst);
    shape(alternate_move.context(),0,1);
    play(alternate_move,Action::SelectSkill,2,Action::SelectSkill,2,1,kFirst);
    play(low_hit,Action::SelectSkill,0,Action::Skip,0,0,kFirst);
    play(low_hit,Action::Skip,0,Action::SelectSkill,3,1,kSecond,false,true);
    play(cast_miss,Action::SelectSkill,1,Action::SelectSkill,0,0,kSecond,true);
    CHECK(!active(cast_miss.context(),kFirst) && !active(cast_miss.context(),kSecond),"real opening natural miss leaves no original two-timing bridge");

    const auto& root = mother.context();
    CHECK(root.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT,kFear),"original co-ward remains active with already landed non-default stages");
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual second-action six-stage event and co-ward reach same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    // The real opponent is second: start metadata is 1, but the original
    // after-action bucket already emitted its first grant during opening round 0.
    shape(replay,1,0);
    parked.matches(replay,"genuine opponent-owned paired windows, existing boosts and real HP retained");
    auto caster_branch = mother.clone();
    const auto& other = caster_branch->context();
    play(*caster_branch,Action::ChoosePet,1,Action::SelectSkill,0,1,kSecond);
    CHECK(other.on_stage[kOwner] == 1 && active(other,kSecond) &&
              !other.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT,kFear),"real caster replacement loses co-ward but original opponent-owned node boosts current beneficiary");
    const Exact alternate(other);
    auto enemy_branch = mother.clone();
    const auto& changed = enemy_branch->context();
    play(*enemy_branch,Action::Skip,0,Action::ChoosePet,1,1,kSecond);
    CHECK(changed.on_stage[kFoe] == 1 && !active(changed,kFirst) && !active(changed,kSecond),"real opponent replacement invalidates its original registered epoch");
    play(*enemy_branch,Action::Skip,0,Action::SelectSkill,0,1,kSecond);
    const Exact cancelled(changed);
    for (int i=1; i<=4; ++i) {
        const int slot = i == 1 ? 1 : i < 4 ? 2 : 0;
        const int boost = std::min(i,3);
        const Exact before(direct.context());
        const auto actual = play(*fork,Action::SelectSkill,2,Action::SelectSkill,slot,boost,slot == 2 ? kFirst : kSecond);
        before.matches(direct.context(),"actual simultaneous inputs cannot advance the independent battle");
        const auto ref = play(direct,Action::SelectSkill,2,Action::SelectSkill,slot,boost,slot == 2 ? kFirst : kSecond);
        CHECK(actual == ref,"real matched inputs reproduce damage of original live or expired stage changes");
        Exact(direct.context()).matches(replay,"real HP, finite PP, stages, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"actual boost continuation leaves original parked decision alone");
        alternate.matches(other,"genuine caster replacement stays separate");
        cancelled.matches(changed,"genuine opponent replacement stays separate");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
