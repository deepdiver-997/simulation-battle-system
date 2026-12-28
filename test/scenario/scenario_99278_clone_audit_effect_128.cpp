// Real 21174 and 35913 have an authentic one-round damage-to-HP watcher.
// The current implementation doubles actual red AND pink before heal clamping.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 21174, kStrike = 35913, kBasic = 10037;
constexpr int kMixed = 19781, kPink = 20343, kPrep = 32514, kFast = 16308, kMax = 6800, kFoeMax = 10000;

std::array<SeerRobot,2> fixture() {
    const auto own = std::array{kMove,kStrike,kBasic,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"actual damage conversion",own,200,220,kMax);
    const auto reserve = scenario::make_pet(2,"actual conversion reserve",own,190,220,kMax);
    const auto foe = scenario::make_pet(3,"actual incoming damage",{kMixed,kPink,kPrep,kFast,kBasic},140,260,kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
struct Result { int red,pink,dealt,restored; bool operator==(const Result&) const = default; };

Result trade(auto& game,Action own,int slot,int foe_slot,bool converts,bool miss=false) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& foe = pet(ctx,kFoe);
    const auto& selected = caster.skills[slot];
    const auto& attack = foe.skills[foe_slot];
    if (own == Action::SelectSkill) {
        check_native(selected,128,{1});
        CHECK(selected.id == (slot == 0 ? kMove : kStrike) && selected.type == (slot == 0 ? SkillType::Attribute : SkillType::Special) &&
                  selected.power == (slot == 0 ? 0 : 130) && selected.accuracy == (slot == 0 ? 100 : 95) &&
                  selected.must_hit == (slot == 0) && selected.priority == 0 && selected.maxPP == (slot == 0 ? 5 : 10) &&
                  selected.carryEffects.empty(),"both actual one-round carriers retain category, natural accuracy and finite PP");
    }
    if (foe_slot == 0) check_native(attack,93,{100,250});
    if (foe_slot == 1) check_native(attack,28,{5});
    if (foe_slot == 2) check_native(attack,1082,{300,30});
    CHECK((attack.id == std::array{kMixed,kPink,kPrep,kFast,kBasic}.at(foe_slot)),"use real mixed, pure pink, earlier priority and neutral follow-up assets");
    const int pp = selected.pp, foe_pp = attack.pp, hp = target.hp(), old_hp = caster.hp(), foe_hp = foe.hp(), round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (foe_slot == 3) witness.next();
    if (own == Action::SelectSkill && slot == 1) {
        CHECK((witness.next()%100 >= selected.accuracy) == miss,"untouched carrier accuracy governs actual listener registration");
        if (!miss) witness.next();
    }
    if (foe_slot == 1 || foe_slot == 2) CHECK(witness.next()%100 < attack.accuracy,"true pure pink or pre-wound mixed attack lands naturally");
    if (foe_slot != 1 && foe_slot != 3) witness.next();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kFoe], dealt = ctx.ws.raw_attack_damage[kOwner];
    const int pink = foe_slot == 0 ? 250 : foe_slot == 1 ? kMax/5 : foe_slot == 2 ? kFoeMax*30/100 : 0;
    std::vector<std::pair<EventType,int>> ledger, actual;
    int running_hp = hp, healed = 0, last = 0;
    for (int amount : {pink,red}) {
        if (amount <= 0) continue;
        running_hp -= amount;
        ledger.push_back({EventType::EVENT_TAKE_DAMAGE,amount});
        if (converts) {
            last = std::min(kMax-running_hp,amount*2);
            healed += last;
            running_hp += last;
            ledger.push_back({EventType::EVENT_HEAL_RESTORED,last});
        }
    }
    count_events(ctx,from,[&](const auto& e) {
        if (e.target == kOwner && ((e.actor == kFoe && e.type == EventType::EVENT_TAKE_DAMAGE) || e.type == EventType::EVENT_HEAL_RESTORED)) {
            actual.push_back({e.type,e.amount});
        }
        return false;
    });
    CHECK(ledger == actual && target.hp() == running_hp && ctx.ws.last_heal_amount[kOwner] == last,
          "an exact actual event-by-event double of each landed portion heals independently of its kind and clamps to real missing HP");
    CHECK(ctx.roundCount == round+1 && selected.pp == pp-int(own == Action::SelectSkill) && attack.pp == foe_pp-1 &&
              foe_hp-foe.hp() == dealt && (dealt > 0) == (own == Action::SelectSkill && slot == 1 && !miss) &&
              (red > 0) == (foe_slot != 1) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "true selected moves, actual incoming and outgoing normal red, and original finite PP are independent of healing");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == old_hp,"real caster replacement leaves prior conversion result on the earlier pet");
    CHECK(std::ranges::none_of(ctx.event_center_.watchers(),[&](const auto& row) {
        return row.second.duration_rounds > 0 && row.second.register_round+row.second.duration_rounds > ctx.roundCount;
    }),"one-round watcher is no longer active at the real next decision");
    std::cout << "128: round=" << round << " red=" << red << " pink=" << pink << " dealt=" << dealt << " healed=" << healed << std::endl;
    return {red,pink,dealt,healed};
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

Result open(Source& game,int slot,int* before=nullptr) {
    const auto wound = trade(game,Action::Skip,0,2,false);
    const int injured = pet(game.context(),kOwner).hp();
    CHECK(injured == kMax-wound.red-wound.pink,"actual pre-wound lands, giving room for unclamped positive recovery");
    if (before) *before = injured;
    const auto first = trade(game,Action::SelectSkill,slot,0,true);
    CHECK_EQ(first.restored,2*(first.red+first.pink),"actual untruncated red and mixed pink each restore double on existing implementation");
    return first;
}

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), attack(fixture(),1234u), full(fixture(),1234u),
        pure(fixture(),1234u), late(fixture(),1234u), missed(fixture(),14u);
    int injured = 0;
    const auto first = open(mother,0,&injured), straight = open(direct,0), alternative_attack = open(attack,1);
    const auto capped = trade(full,Action::SelectSkill,0,0,true), pink_only = trade(pure,Action::SelectSkill,0,1,true);
    const auto earlier = trade(late,Action::SelectSkill,0,3,false), miss = trade(missed,Action::SelectSkill,1,0,false,true);
    CHECK(first == straight && alternative_attack.dealt > 0 && capped.restored == capped.red+capped.pink &&
              pink_only.restored == kMax/5 && pink_only.red == 0 && earlier.red > 0 && earlier.restored == 0 && miss.restored == 0,
          "real full HP caps positive conversion, pure pink converts without red, and earlier attack or missed cast receives none");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"actual mixed hit and positive conversion reach the same genuine fresh decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kOwner).hp(),injured-first.red-first.pink+first.restored,"128 clone retains the actual red and pink conversion healing on the caster");
    parked.matches(replay,"actual applied heal and no future active turn are copied together");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    trade(*sibling,Action::ChoosePet,1,0,false);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].hp() == pet(root,kOwner).hp(),"real switch leaves physical converted HP only on the original pet");
    const Exact alternate(other);
    for (int slot : {0,4}) {
        const Exact before(direct.context());
        const auto actual = trade(*fork,Action::Skip,0,slot,false);
        before.matches(direct.context(),"actual expired watch does not advance true independent control");
        const auto expected = trade(direct,Action::Skip,0,slot,false);
        CHECK(actual == expected && actual.restored == 0,"continued real physical damage matches without extending the original one-round conversion");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, RNG, buckets and tape match");
        parked.matches(root,"branch future red cannot remove original genuine heals");
        alternate.matches(other,"genuine alternate roster target cannot be advanced by the copy");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
