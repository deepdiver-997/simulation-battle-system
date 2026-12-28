// Complete 20619 and 17520 prove actual outgoing damage conversion; the
// retained TEAM watcher follows a real replacement, not the original pet.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kWindow = 20619, kAttack = 17520,
    kBasic = 10037, kPink = 28849, kMixed = 19781, kMax = 6800, kTargetMax = 12000;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kWindow,kAttack,kBasic,kPink,kBasic};
    const auto own = scenario::make_pet(1,"actual outgoing heal caster",moves,200,220,kMax);
    const auto reserve = scenario::make_pet(1,"actual outgoing heal reserve",moves,190,220,kMax);
    const auto foe = scenario::make_pet(2,"actual incoming and outgoing damage target",{kMixed,kPink,kBasic,kBasic,kBasic},140,180,kTargetMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int active(const BattleContext& ctx,int opened,int duration) {
    int handle = -1;
    for (const auto& [id,w] : ctx.event_center_.watchers()) {
        if (w.register_round+w.duration_rounds <= ctx.roundCount) continue;
        CHECK(handle < 0 && w.type == EventType::EVENT_TAKE_DAMAGE && w.owner == kOwner && w.register_round == opened &&
                  w.duration_rounds == duration && w.scope_ == WatcherScope::TEAM && !w.once && w.source_effect_id == 0 &&
                  w.clone_copyable && w.fn,"retained real TEAM damage watcher has exact lifetime, owner and closure contract");
        handle = id;
    }
    return handle;
}

struct Loss { int out_red,out_pink,in_red,in_fixed,in_pink,healed; bool operator==(const Loss&) const = default; };

Loss exchange(auto& game,Action own,int slot,int foe_slot,int denom,bool miss=false) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& foe = pet(ctx,kFoe);
    const auto& move = caster.skills[slot];
    if (own == Action::SelectSkill) {
        if (slot < 2) {
            check_native(move,89,slot == 0 ? std::initializer_list<int>{5,4} : std::initializer_list<int>{2,3});
            CHECK(move.id == (slot == 0 ? kWindow : kAttack) && move.type == (slot == 0 ? SkillType::Attribute : SkillType::Physical) &&
                      move.power == (slot == 0 ? 0 : 160) && move.accuracy == (slot == 0 ? 100 : 95) &&
                      move.must_hit == (slot == 0) && move.maxPP == (slot == 0 ? 10 : 5) && move.priority == 0 && move.carryEffects.empty(),
                  "whole original Attribute and physical lifesteal carriers keep finite PP and real hit metadata");
        } else if (slot == 3) check_native(move,28,{2});
        else CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"real plain red follow-up has no heal natively");
    }
    if (foe_slot == 0) check_native(foe.skills[0],93,{100,250});
    if (foe_slot == 1) check_native(foe.skills[1],28,{2});
    const int hp = target.hp(), old_hp = caster.hp(), foe_hp = foe.hp(), round = ctx.roundCount;
    const int pp = move.pp, foe_pp = foe_slot < 0 ? 0 : foe.skills[foe_slot].pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (own == Action::SelectSkill && slot == 1) CHECK((witness.next()%100 >= move.accuracy) == miss,"physical carrier uses real 95 percent accuracy");
    if (own == Action::SelectSkill && (slot == 1 || slot == 2) && !miss) witness.next();
    if (foe_slot == 0 || foe_slot == 2) witness.next();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe_slot < 0 ? Action::Skip : Action::SelectSkill,std::max(0,foe_slot));
    fresh_decision(ctx);
    const int out_red = ctx.ws.raw_attack_damage[kOwner], in_red = ctx.ws.raw_attack_damage[kFoe];
    const int out_pink = own == Action::SelectSkill && slot == 3 ? kTargetMax/2 : 0;
    const int in_fixed = foe_slot == 0 ? 250 : 0, in_pink = foe_slot == 1 ? kMax/2 : 0;
    std::vector<std::pair<EventType,int>> actual,expected;
    int healed = 0;
    for (int amount : {out_pink,out_red}) {
        if (amount <= 0) continue;
        expected.emplace_back(EventType::EVENT_TAKE_DAMAGE,amount);
        const int applied = denom > 0 ? std::min(kMax-hp-healed,amount/denom) : 0;
        if (applied > 0) expected.emplace_back(EventType::EVENT_HEAL_RESTORED,applied);
        healed += applied;
    }
    count_events(ctx,from,[&](const auto& e) {
        if ((e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe) ||
            (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner)) actual.emplace_back(e.type,e.amount);
        return false;
    });
    CHECK(actual == expected,"89 cloned TEAM watcher restores the exact original portion of actual outgoing damage");
    CHECK(ctx.roundCount == round+1 && hp-target.hp() == in_red+in_fixed+in_pink-healed && foe_hp-foe.hp() == out_red+out_pink &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && pp-move.pp == int(own == Action::SelectSkill) &&
              (foe_slot < 0 || foe_pp-foe.skills[foe_slot].pp == 1),"real red, fixed, pink and recovery retain independent HP ledgers and finite PP");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == old_hp,
                                        "genuine replacement receives new incoming damage and leaves old caster unchanged");
    std::cout << "89: round=" << round << " red=" << out_red << " pink=" << out_pink << " restored=" << healed << std::endl;
    return {out_red,out_pink,in_red,in_fixed,in_pink,healed};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), assault(fixture(),1234u), full(fixture(),1234u), missed(fixture(),14u);
    const auto opened = exchange(mother,Action::SelectSkill,0,0,4);
    const auto ref = exchange(direct,Action::SelectSkill,0,0,4);
    CHECK(opened == ref && opened.in_red+opened.in_fixed > 0 && opened.healed == 0,
          "actual independent native watcher opens and never heals its incoming damage");
    exchange(assault,Action::Skip,0,1,0);
    const auto immediate = exchange(assault,Action::SelectSkill,1,-1,3);
    const auto capped = exchange(full,Action::SelectSkill,1,-1,3);
    const auto missed_hit = exchange(missed,Action::SelectSkill,1,-1,0,true);
    CHECK(immediate.out_red > 0 && immediate.healed == immediate.out_red/3 && active(assault.context(),1,2) > 0 &&
              capped.out_red > 0 && capped.healed == 0 && missed_hit.out_red == 0 && active(missed.context(),0,2) < 0,
          "the real attack carrier heals its own hit with one-third, clamps at full HP and never registers after a natural miss");
    const auto& root = mother.context();
    const int handle = active(root,0,5);
    CHECK(handle > 0 && active(direct.context(),0,5) == handle,"both real original Attribute casts produce one live watcher");
    const Exact parked(root);
    parked.matches(direct.context(),"original injured decision and live watch come from independently repeated moves");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(active(replay,0,5),handle,"cloned live original TEAM watcher keeps the exact handle and expiry");
    parked.matches(replay,"actual original HP and watcher history are copied before continuation");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    exchange(*sibling,Action::ChoosePet,1,1,4);
    const auto pink = exchange(*sibling,Action::SelectSkill,3,-1,4);
    CHECK(pink.out_red == 0 && pink.out_pink == kTargetMax/2 && pink.healed == pink.out_pink/4 && active(other,0,5) == handle,
          "real pure pink heals the genuinely hurt replacement via the original TEAM watcher");
    const Exact alternate(other);
    for (int i=1; i<=5; ++i) {
        const Exact before(direct.context());
        const auto actual = exchange(*fork,Action::SelectSkill,2,-1,i<5 ? 4 : 0);
        before.matches(direct.context(),"true outgoing red in the clone never advances independent play");
        const auto expected = exchange(direct,Action::SelectSkill,2,-1,i<5 ? 4 : 0);
        CHECK(actual == expected && (actual.healed > 0) == (i<5),"original TEAM lifetime heals four future red hits and expires before the fifth");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, levels, raw timers, buckets, RNG and tape match");
        parked.matches(root,"genuine healing and expiry leave parked source intact");
        alternate.matches(other,"true different actor and damage type remain isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
