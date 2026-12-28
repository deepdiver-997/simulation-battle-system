// Full popular 28647 keeps its original 53 and 58 clauses with 702.
// Real first and second critical actions use their separate healing probes.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 702, kFull = 28647, kSingle = 28040, kCrit = 21960;
constexpr int kWound = 20343, kSlow = 10037, kFast = 11043, kMax = 6800;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kFull,kSingle,kCrit,kSlow,kSlow};
    const auto own = scenario::make_pet(1,"actual critical restoration holder",moves,200,220,kMax);
    const auto reserve = scenario::make_pet(1,"actual critical restoration replacement",moves,200,220,kMax);
    const auto foe = scenario::make_pet(2,"actual wound and order witness",{kWound,kSlow,kFast,kSlow,kSlow},140,180,8000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* node(const BattleContext& ctx,State timing,int start) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,entry] : ctx.skills_effects.at(timing,kOwner)) {
        if (entry.getEffectId() != kEffect || entry.isExpired(ctx.roundCount) || entry.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *entry.getEffect();
        const auto cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[1].effect.logic;
        CHECK(!found && entry.getTriggerState() == timing && entry.owner() == kOwner && entry.source_id_ == kEffect &&
                  entry.scope_ == EffectScope::ON_STAGE && !entry.once_ && entry.getRegisteredRound() == start &&
                  entry.getDurationRounds() == 2 && e.logic == cast && EffectFactory::is_clone_audited(e) &&
                  e.args.owned_int_args == std::vector({kOwner}) && e.args.owned_vec_offsets == std::vector({0}) &&
                  e.args.owned_vec_sizes == std::vector({1}),"original split probe retains its source timing, true epoch and owned payload");
        found = &entry;
    }
    return found;
}

void wound(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,28,{5});
    SbsRng witness(ctx.rng());
    witness.next();
    const int pp = move.pp, round = ctx.roundCount;
    CHECK(move.id == kWound && !move.must_hit && move.accuracy == 100 && move.priority == 0 && move.maxPP == 20,
          "whole original pure pink wound move keeps natural accuracy and does not set earlier priority");
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pet(ctx,kOwner).hp() == kMax-kMax/5 && pp-move.pp == 1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"original wound comes from true earlier pure pink, not assigned HP");
}

void open(Source& game,int slot,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 3,"full popular carrier retains all three original clauses");
        const auto ids = std::array{53,kEffect,58};
        const auto args = std::array{std::vector{kOwner,kFoe,2,2},std::vector{kOwner,kFoe,2},std::vector{kOwner,kFoe,2}};
        for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                             EffectFactory::is_clone_audited(hit[i].effect),
                                                         "unchanged popular contribution order, native audited identities, and original integer payloads");
    } else check_native(move,slot == 1 ? kEffect : 58,{2});
    CHECK(move.id == (std::array{kFull,kSingle,kCrit}[slot]) && move.type == SkillType::Attribute && move.carryEffects.empty() &&
              move.maxPP == (slot == 2 ? 5 : 10) && move.must_hit == (slot == 2) && move.priority == 0,
          "true Attribute carriers keep their original hit gates and finite PP");
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (!move.must_hit) CHECK((witness.next()%100 >= move.accuracy) == miss,"opening carrier uses original 95 percent natural hit");
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const bool opens = slot != 2 && !miss;
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && hp == pet(ctx,kOwner).hp() && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              bool(node(ctx,kFirst,round+1)) == opens && bool(node(ctx,kSecond,round+1)) == opens,
          "original next-round pair is present after genuine landing only and never heals the opening wound immediately");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_HEAL_RESTORED; }),0,
             "the actual arming Attribute does not heal without a later critical hit");
}

struct Hit { int dealt,incoming,restored; bool operator==(const Hit&) const = default; };

Hit trade(auto& game,int foe_slot,bool crit,bool heal) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[3];
    const auto& rival = pet(ctx,kFoe).skills[foe_slot];
    CHECK(move.id == kSlow && move.must_hit && move.critical_strike_rate == 0 && move.maxPP == 20 && move.effectBranches().empty() &&
              rival.id == (foe_slot == 1 ? kSlow : kFast) && rival.must_hit && rival.priority == (foe_slot == 1 ? 0 : 1) &&
              rival.critical_strike_rate == 0,"actual ordinary attacks have no base crit or other mechanics, and native priority controls order");
    const int hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp(), pp = move.pp, foe_pp = rival.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next();
    witness.next();
    submit(game,kOwner,Action::SelectSkill,3);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int dealt = ctx.ws.raw_attack_damage[kOwner], incoming = ctx.ws.raw_attack_damage[kFoe];
    const bool second = ctx.is_second_mover(kOwner);
    const int restored = heal ? kMax-hp+(second ? incoming : 0) : 0;
    CHECK_EQ(pet(ctx,kOwner).hp(),hp-incoming+restored,"702 copied probe restores the actual wound on the correct critical action");
    CHECK(ctx.roundCount == round+1 && second == (foe_slot == 2) && ctx.crit_happened[kOwner] == crit &&
              pp-move.pp == 1 && foe_pp-rival.pp == 1 && dealt > 0 && incoming > 0 && foe_hp-pet(ctx,kFoe).hp() == dealt &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"true earlier or later crit, positive red, untouched odds and original finite PP agree");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == restored;
    }),int(restored > 0),"the real critical healing ledger agrees with actual HP restoration");
    std::cout << "702: round=" << round << " second=" << second << " critical=" << crit << " red=" << dealt
              << " incoming=" << incoming << " healed=" << restored << std::endl;
    return {dealt,incoming,restored};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), no_crit(fixture(),1234u), single(fixture(),1234u), missed(fixture(),2u);
    for (auto* g : {&mother,&direct,&no_crit,&single,&missed}) wound(*g);
    open(mother,0);
    open(direct,0);
    open(no_crit,1);
    open(single,2);
    open(single,1);
    open(missed,0,true);
    CHECK(trade(no_crit,1,false,false).restored == 0 && trade(single,1,true,true).restored == kMax/5 &&
              trade(missed,1,false,false).restored == 0,"standalone native 702 heals only when a separate true 58 grants critical, while false and miss controls don't");
    const auto& root = mother.context();
    constexpr int start = 2;
    const Exact parked(root);
    parked.matches(direct.context(),"actual initial HP, all original co-carrier effects and bridge timing are independently reproducible");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(node(replay,kFirst,start) && node(replay,kSecond,start),"copy inherits both true later decision probe nodes");
    parked.matches(replay,"genuine original marked pair and full co-carrier state survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::SelectSkill,1);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !node(other,kFirst,start) && !node(other,kSecond,start) &&
              other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp() && pet(other,kOwner).hp() < kMax,
          "actual damaged replacement loses original stage-local probes and retains the earlier member's own wound");
    trade(*sibling,1,false,false);
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const auto actual = trade(*fork,i > 0 ? 2 : 1,i<2,i<2);
        before.matches(direct.context(),"actual cloned critical restoring HP cannot advance independent play");
        const auto expected = trade(direct,i > 0 ? 2 : 1,i<2,i<2);
        CHECK(actual == expected && (actual.restored > 0) == (i<2),"the real first and second probe each heal and genuine expiry stops both");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, timing buckets, RNG and tape match");
        parked.matches(root,"cloned healing and real red do not change source");
        alternate.matches(other,"genuine wounded replacement remains separately parked");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
