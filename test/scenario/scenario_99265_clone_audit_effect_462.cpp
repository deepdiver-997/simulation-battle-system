// Full 22092 retains both original stat clauses and a TEAM fixed-response
// watcher. Distinguish periodic/pink-only input from actual landed red.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 22092, kStrike = 15789, kMixed = 19781, kOnlyPink = 28849, kBasic = 10037, kFast = 11043;
constexpr int kOwnerMax = 6800;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kMove,kStrike,kBasic,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"fixed reflection caster",party,200,220,kOwnerMax);
    const auto reserve = scenario::make_pet(2,"fixed reflection reserve",party,190,200,kOwnerMax);
    const auto foe = scenario::make_pet(3,"fixed reflection attacker",{kMixed,kOnlyPink,kBasic,kFast,kBasic},140,180,7300);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int active(const BattleContext& ctx,int opened) {
    int count = 0, handle = -1;
    for (const auto& [id,w] : ctx.event_center_.watchers()) {
        if (w.register_round+w.duration_rounds <= ctx.roundCount) continue;
        CHECK(w.type == EventType::EVENT_TAKE_DAMAGE && w.owner == kOwner && w.register_round == opened && w.duration_rounds == 3 &&
                  w.scope_ == WatcherScope::TEAM && !w.once && w.source_effect_id == 0 && w.clone_copyable && w.fn,
              "zero-source original TEAM watcher retains timing, actual closure, copy contract and original lifetime");
        ++count;
        handle = id;
    }
    CHECK(count <= 1,"only the exact observed watcher can answer real red");
    return handle;
}

void inspect(const Skills& move,int slot) {
    if (slot == 1) {
        check_native(move,462,{3,150});
        CHECK(move.id == kStrike && move.type == SkillType::Physical && move.power == 160 && move.accuracy == 95 && !move.must_hit &&
                  move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(),"complete real physical alternative retains original finite PP and natural accuracy");
        return;
    }
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {4,4,462};
    const std::array args {std::vector{kOwner,kFoe,1,100,2},std::vector{kOwner,kFoe,3,100,2},std::vector{kOwner,kFoe,3,50}};
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100 && move.priority == 0 &&
              move.maxPP == 10 && move.carryEffects.empty() && hit.size() == ids.size(),"complete real Attribute includes both original stat clauses");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && !Skills::is_parsed_unit_effect(e),"all native co-carriers keep order, true params and original runtime route");
    }
}

struct Result { int incoming,own_red,reflected; bool operator==(const Result&) const = default; };

Result react(auto& game,Action own,int slot,int foe_slot,int reflected,bool misses=false) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& foe = pet(ctx,kFoe);
    const auto& selected = caster.skills[slot];
    const auto& attack = foe.skills[foe_slot];
    const int hp = target.hp(), old_hp = caster.hp(), foe_hp = foe.hp(), pp = selected.pp, foe_pp = attack.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    if (own == Action::SelectSkill) inspect(selected,slot);
    if (foe_slot == 0) check_native(attack,93,{100,250});
    if (foe_slot == 1) check_native(attack,28,{2});
    const int pink = foe_slot == 0 ? 250 : foe_slot == 1 ? kOwnerMax/2 : 0;
    CHECK((attack.must_hit && attack.id == std::array{kMixed,kOnlyPink,kBasic,kFast}.at(foe_slot)),"actual incoming red, mixed, pure pink or fast attack uses complete original skill");
    SbsRng witness(ctx.rng());
    if (own == Action::SelectSkill && slot == 1) {
        CHECK((witness.next()%100 >= selected.accuracy) == misses,"original physical carrier uses actual accuracy");
        if (!misses) witness.next();
    }
    if (foe_slot != 1) witness.next();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int incoming = ctx.ws.raw_attack_damage[kFoe], outgoing = ctx.ws.raw_attack_damage[kOwner];
    CHECK_EQ(foe_hp-foe.hp()-outgoing,reflected,"462 copied original TEAM watcher returns exact fixed damage after actual red");
    CHECK(ctx.roundCount == round+1 && hp-target.hp() == incoming+pink && (incoming > 0) == (foe_slot != 1) &&
              attack.pp == foe_pp-1 && selected.pp == pp-int(own == Action::SelectSkill) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "original attacker damage still lands, preserving all actual red and pink, finite PP and RNG");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == old_hp,"TEAM watcher follows the side but leaves the old genuine pet's HP unchanged");
    std::vector<int> ledger, expected;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE) return false;
        if (e.target == kOwner) {
            CHECK(e.amount == (e.damage_kind == int(DamageKind::NORMAL) ? incoming : pink),"real actual originating damage matches its independent red or pink subtotal");
            ledger.push_back(e.damage_kind);
        } else if (e.target == kFoe && e.damage_kind == int(DamageKind::FIXED)) {
            CHECK(e.amount == reflected && e.actor == kOwner,"actual response fixed is attributed to the original owner side exactly once");
            ledger.push_back(-1);
        }
        return false;
    });
    if (pink) expected.push_back(int(foe_slot == 0 ? DamageKind::FIXED : DamageKind::PERCENT_VALUE));
    if (incoming) expected.push_back(int(DamageKind::NORMAL));
    if (reflected) expected.push_back(-1);
    CHECK(ledger == expected,"real mixed attack emits one response only after landed red; pure pink and expiry do not pay");
    std::cout << "462: round=" << round << " incoming=" << attack.id << " red=" << incoming
              << " pink=" << pink << " return=" << reflected << std::endl;
    return {incoming,outgoing,reflected};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), red_carrier(fixture(),1234u), late(fixture(),1234u), missed(fixture(),14u);
    const auto first = react(mother,Action::SelectSkill,0,0,50), ref = react(direct,Action::SelectSkill,0,0,50);
    const auto alternate_move = react(red_carrier,Action::SelectSkill,1,0,150);
    const auto late_open = react(late,Action::SelectSkill,0,3,0);
    const auto miss = react(missed,Action::SelectSkill,1,0,0,true);
    CHECK(first == ref && first.own_red == 0 && alternate_move.own_red > 0 && late_open.incoming > 0 && miss.own_red == 0 &&
              active(red_carrier.context(),0) > 0 && active(late.context(),0) > 0 && active(missed.context(),0) < 0,
          "whole real casts show 50 and 150, true incoming-before-opening and original miss without a watcher");
    react(late,Action::Skip,0,2,50);
    const auto& root = mother.context();
    CHECK(root.ability_levels[kOwner][1] == 2 && root.ability_levels[kOwner][3] == 2,"both original raw co-boosts are physically present on the caster");
    const Exact parked(root);
    const int handle = active(root,0);
    CHECK(handle > 0 && active(direct.context(),0) == handle,"independent original watcher and actual opening physical damage agree");
    parked.matches(direct.context(),"real initial red, pink and response reach the same genuine decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(active(replay,0),handle,"copied source retains exact original TEAM reflection handle");
    parked.matches(replay,"actual initial incoming red and reciprocal fixed HP survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    react(*sibling,Action::ChoosePet,1,0,50);
    CHECK(active(other,0) == handle && other.ability_levels[kOwner][1] == 0 && other.ability_levels[kOwner][3] == 0,
          "true caster switch loses co-boosts but original TEAM fixed response remains active");
    const Exact alternate(other);
    for (const auto [slot,value] : std::array{std::pair{1,0},std::pair{2,50},std::pair{2,0}}) {
        const Exact before(direct.context());
        const auto actual = react(*fork,Action::Skip,0,slot,value);
        before.matches(direct.context(),"actual copied response does not advance independent combat");
        const auto independent = react(direct,Action::Skip,0,slot,value);
        CHECK(actual == independent,"genuinely identical mixed, pure pink and expiry inputs give exact independent outcomes");
        Exact(direct.context()).matches(replay,"real HP, finite PP, raw timers, stages, buckets, RNG and tape agree");
        parked.matches(root,"real repeating response leaves the original source untouched");
        alternate.matches(other,"genuine other roster target and response stay isolated");
    }
    CHECK(active(replay,0) < 0 && active(root,0) == handle,"exclusive real expiry is branch-local");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
