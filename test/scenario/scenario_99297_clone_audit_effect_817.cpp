// Complete 24715 retains 89 outgoing healing and 843 priority alongside 817.
// Real incoming red creates a distinct next-round mark on its actual attacker.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 817, kFull = 24715, kSolo = 26442;
constexpr int kMixed = 19781, kPink = 28849, kBasic = 10037, kMax = 7000;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual response marker holder",{kFull,kSolo,kBasic,kBasic,kBasic},205,220,kMax);
    const auto party = std::array{kMixed,kPink,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"actual incoming mark recipient",party,140,180,8500);
    const auto reserve = scenario::make_pet(2,"genuine unmarked replacement",party,140,180,8500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* mark(const BattleContext& ctx,int start) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kFoe)) {
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kFoe]) continue;
        const auto& e = *node.getEffect();
        const auto cast = pet(ctx,kOwner).skills[1].effectBranches().at(SkillExecResult::HIT).front().effect.logic;
        CHECK(!found && node.owner() == kFoe && node.getTriggerState() == kTiming && node.source_id_ == kEffect &&
                  node.scope_ == EffectScope::ON_STAGE && !node.once_ && node.getRegisteredRound() == start && node.getDurationRounds() == 1 &&
                  e.logic == cast && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector({kFoe,kOwner}) &&
                  e.args.owned_vec_offsets == std::vector({0}) && e.args.owned_vec_sizes == std::vector({2}),
              "real response owns the attacker bucket, original epoch, exact next-round timing and owned operands");
        found = &node;
    }
    return found;
}

std::vector<int> watchers(const BattleContext& ctx,int opened) {
    std::vector<int> found;
    for (const auto& [id,w] : ctx.event_center_.watchers()) {
        if (w.register_round+w.duration_rounds <= ctx.roundCount) continue;
        CHECK(w.type == EventType::EVENT_TAKE_DAMAGE && w.owner == kOwner && w.register_round == opened && w.duration_rounds == 3 &&
                  w.scope_ == WatcherScope::TEAM && !w.once && w.source_effect_id == 0 && w.clone_copyable && w.fn,
              "actual coexisting TEAM watcher entries keep original duration, scope, owner and closure classification");
        found.push_back(id);
    }
    std::sort(found.begin(),found.end());
    return found;
}

struct Hit { int in_red,in_pink,out_red,raw,heal; bool operator==(const Hit&) const = default; };

Hit turn(auto& game,Action own,int slot,Action foe_action,int foe_slot,bool doubled,bool healing) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& old = pet(ctx,kFoe);
    const auto& foe = foe_action == Action::ChoosePet ? ctx.seerRobot[kFoe].elfPets[foe_slot] : old;
    const auto& rival = old.skills[foe_slot];
    if (own == Action::SelectSkill) {
        if (slot == 0) {
            const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
            const auto ids = std::array{89,843,kEffect};
            const auto args = std::array{std::vector{kOwner,kFoe,3,2},std::vector{kOwner,kFoe,2,2},std::vector{kOwner,kFoe,3}};
            CHECK(move.id == kFull && move.must_hit && move.maxPP == 5 && move.priority == 0 && move.carryEffects.empty() && hit.size() == ids.size(),
                  "popular native Attribute retains all three original clauses and finite PP");
            for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                                 EffectFactory::is_clone_audited(hit[i].effect),"native companion order and exact argument ownership stay unchanged");
        } else if (slot == 1) {
            check_native(move,kEffect,{3});
            CHECK(move.id == kSolo && !move.must_hit && move.accuracy == 100 && move.maxPP == 10,"genuine standalone Attribute has its original natural accuracy");
        } else CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"true plain red attack has zero independent amplification");
    }
    if (foe_action == Action::SelectSkill) {
        if (foe_slot == 0) check_native(rival,93,{100,250});
        if (foe_slot == 1) check_native(rival,28,{2});
        CHECK(rival.id == (std::array{kMixed,kPink,kBasic}[foe_slot]) && rival.must_hit,"real mixed red, pure pink and plain red skills are intact");
    }
    const int round = ctx.roundCount, hp = pet(ctx,kOwner).hp(), target_hp = foe.hp(), old_hp = old.hp(), pp = move.pp, opp_pp = rival.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (own == Action::SelectSkill && slot != 0) witness.next();
    if (foe_action == Action::SelectSkill && foe_slot != 1) witness.next();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe_action,foe_slot);
    fresh_decision(ctx);
    const int in_red = ctx.ws.raw_attack_damage[kFoe], raw = ctx.ws.raw_attack_damage[kOwner];
    const int out_red = target_hp-foe.hp();
    const int in_pink = foe_action == Action::SelectSkill ? (foe_slot == 0 ? 250 : foe_slot == 1 ? kMax/2 : 0) : 0;
    const int restored = healing ? std::min(kMax-hp,out_red/2) : 0;
    CHECK_EQ(out_red,raw*(doubled ? 2 : 1),"817 copied attacker-owned mark doubles the actual next-round red");
    CHECK(ctx.roundCount == round+1 && hp-pet(ctx,kOwner).hp() == in_red+in_pink-restored && pp-move.pp == int(own == Action::SelectSkill) &&
              opp_pp-rival.pp == int(foe_action == Action::SelectSkill) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual incoming fixed and red, independent outgoing heal, natural variance and finite PP reconcile");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == out_red;
    }),int(out_red > 0),"next-round genuine mark changes real red, not only its display");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == restored;
    }),int(restored > 0),"native 89 companion really restores its original amount and never substitutes for mark evidence");
    if (foe_action == Action::ChoosePet) CHECK(ctx.on_stage[kFoe] == foe_slot && old.hp() == old_hp,
                                               "true replacement of marked attack recipient preserves earlier creature's HP");
    std::cout << "817: round=" << round << " in=" << in_red << " pink=" << in_pink << " pre=" << raw
              << " out=" << out_red << " heal=" << restored << std::endl;
    return {in_red,in_pink,out_red,raw,restored};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), pure(fixture(),1234u), solo(fixture(),1234u);
    const auto first = turn(mother,Action::SelectSkill,0,Action::SelectSkill,0,false,false);
    const auto reference = turn(direct,Action::SelectSkill,0,Action::SelectSkill,0,false,false);
    turn(pure,Action::SelectSkill,0,Action::Skip,0,false,false);
    const auto no_red = turn(pure,Action::Skip,0,Action::SelectSkill,1,false,false);
    const auto solo_red = turn(solo,Action::SelectSkill,1,Action::SelectSkill,2,false,false);
    CHECK(first == reference && first.in_red > 0 && first.in_pink == 250 && no_red.in_red == 0 && no_red.in_pink == kMax/2 &&
              !mark(pure.context(),2) && solo_red.in_red > 0 && mark(solo.context(),1) && watchers(solo.context(),0).size() == 1,
          "actual red alone creates next-round mark; genuine mixed red plus fixed registers one, pure pink none, and standalone marks independently");
    const auto& root = mother.context();
    const auto handles = watchers(root,0);
    CHECK(handles.size() == 2 && handles == watchers(direct.context(),0) && mark(root,1),
          "the exact original outgoing and incoming TEAM watches are allocated in carrier order, and already created a real independent mark");
    const Exact parked(root);
    parked.matches(direct.context(),"native real red and both registered clauses reach same independent source decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(mark(replay,1) && watchers(replay,0) == handles,"successful branch retains the actual mark and both separate TEAM watchers");
    parked.matches(replay,"actual preceding damage, genuine live node and watcher history survive clone admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto alternate_hit = turn(*sibling,Action::SelectSkill,2,Action::ChoosePet,1,false,true);
    CHECK(other.on_stage[kFoe] == 1 && !mark(other,1) && watchers(other,0) == handles,"true attack-recipient swap clears mark without touching either original TEAM watch");
    const Exact alternate(other);
    for (int i=0; i<4; ++i) {
        const Exact before(direct.context());
        const bool incoming = i == 1;
        const auto owner_action = incoming ? Action::Skip : Action::SelectSkill;
        const int owner_slot = incoming ? 0 : 2;
        const auto foe_action = incoming ? Action::SelectSkill : Action::Skip;
        const int foe_slot = incoming ? 2 : 0;
        const auto actual = turn(*fork,owner_action,owner_slot,foe_action,foe_slot,i == 0 || i == 2,i == 0);
        if (i == 0) CHECK(actual.raw == alternate_hit.raw && actual.out_red == 2*alternate_hit.out_red && cursor(replay) == cursor(other),
                          "actual replacement's otherwise identical red lacks the borrowed next-turn mark");
        if (incoming) CHECK(mark(replay,3) && watchers(replay,0).empty(),"817 copied live watcher creates the genuine later attacker mark after a new real red hit");
        before.matches(direct.context(),"original copied reactive damage cannot advance independent live play");
        const auto ref = turn(direct,owner_action,owner_slot,foe_action,foe_slot,i == 0 || i == 2,i == 0);
        CHECK(actual == ref,"a real original first mark, watcher-created later mark and expiry all give identical HP ledgers");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, buckets, RNG and complete tape agree");
        parked.matches(root,"actual copied red and watcher dispatch cannot modify parked source");
        alternate.matches(other,"genuine unmarked alternative remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
