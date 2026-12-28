// True 15676 blocks qualifying red below 300, not its paired fixed 250.
// True 16864 produces exactly 300 at FLOOR before the original strict BLOCK.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 15676, kAlt = 16147, kPlain = 10037, kMixed = 19781, kExactFloor = 16864;

std::array<SeerRobot,2> fixture(int attack=180,bool slow=false) {
    const auto moves = std::array{kMove,kAlt,kPlain,kPlain,kPlain};
    const auto caster = scenario::make_pet(1,"strict red-block caster",moves,200,220,6900);
    const auto reserve = scenario::make_pet(2,"strict red-block reserve",moves,190,220,6900);
    const auto foe = scenario::make_pet(3,"strict red-block probe",{kMixed,kExactFloor,kPlain,kPlain,kPlain},slow ? 250 : 140,attack,7800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
struct Hit { int raw,red,pink; bool operator==(const Hit&) const = default; };

Hit trade(auto& game,Action own,int slot,int foe_slot,bool block) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& selected = caster.skills[slot];
    const auto& attack = pet(ctx,kFoe).skills[foe_slot];
    if (own == Action::SelectSkill && slot < 2) {
        if (slot == 0) check_native(selected,576,{3,300});
        else check_native(selected,576,{2,200});
        CHECK(selected.id == (slot == 0 ? kMove : kAlt) && selected.type == (slot == 0 ? SkillType::Special : SkillType::Physical) &&
                  selected.power == 160 && selected.must_hit == (slot == 0) && selected.accuracy == (slot == 0 ? 100 : 95) &&
                  selected.maxPP == 5 && selected.priority == 0 && selected.carryEffects.empty(),"actual original threshold carriers keep hit behavior, native values and finite PP");
    }
    if (own == Action::SelectSkill && slot == 2) CHECK(selected.id == kPlain && selected.must_hit && selected.effectBranches().empty(),"true default pipeline control keeps the same guaranteed red variance draw");
    if (foe_slot == 0) check_native(attack,93,{100,250});
    if (foe_slot == 1) check_native(attack,447,{300});
    const int hp = target.hp(), old_hp = caster.hp(), pp = selected.pp, opp_pp = attack.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (own == Action::SelectSkill && slot == 1) CHECK(witness.next()%100 < selected.accuracy,"real alternate carrier hits at original natural accuracy");
    const bool foe_first = own == Action::SelectSkill && caster.numericalBase[NumericalPropertyIndex::SPEED] < pet(ctx,kFoe).numericalBase[NumericalPropertyIndex::SPEED];
    if (foe_first) {
        CHECK(attack.must_hit,"actual earlier opposing cast selects a guaranteed original attack");
    }
    if (!attack.must_hit) CHECK(witness.next()%100 < attack.accuracy,"real 300-floor probe lands at its natural observation seed");
    if (own == Action::SelectSkill) witness.next();
    witness.next();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int raw = ctx.ws.raw_attack_damage[kFoe], red = hp-target.hp()-(foe_slot == 0 ? 250 : 0), pink = foe_slot == 0 ? 250 : 0;
    const int before_block = foe_slot == 1 ? std::max(300,raw) : raw;
    CHECK_EQ(red,block ? 0 : before_block,"576 copied strict BLOCK suppresses actual below-threshold red only");
    CHECK(raw > 0 && target.hp() > 0 && ctx.roundCount == round+1 && attack.pp == opp_pp-1 &&
              selected.pp == pp-int(own == Action::SelectSkill) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "original real red, separate fixed, finite PP and untouched stream match genuine actions");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == old_hp,
                                        "actual replacement takes its own red and fixed without wounding the old caster");
    for (const auto kind : {DamageKind::NORMAL,DamageKind::FIXED}) {
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
                   e.damage_kind == int(kind) && e.amount == (kind == DamageKind::NORMAL ? red : pink);
        }),int(kind == DamageKind::NORMAL ? red > 0 : pink > 0),"actual landed red is distinct from the real unavoidable fixed portion");
    }
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ATTACK_BLOCKED && e.actor == kFoe && e.target == kOwner;
    }),int(block),"real zeroing produces a blocked-attack event, not a falsely synthesized immunity ticket");
    std::cout << "576: round=" << round << " raw=" << raw << " pre-block=" << before_block << " red=" << red << " fixed=" << pink << std::endl;
    return {raw,red,pink};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), plain(fixture(),1234u),
        high(fixture(490),1234u), slow(fixture(180,true),1234u), alt(fixture(135),1234u);
    const auto first = trade(mother,Action::SelectSkill,0,0,true), control = trade(direct,Action::SelectSkill,0,0,true),
        ordinary = trade(plain,Action::SelectSkill,2,0,false), above = trade(high,Action::SelectSkill,0,0,false),
        later = trade(slow,Action::SelectSkill,0,0,false), second_carrier = trade(alt,Action::SelectSkill,1,0,true);
    CHECK(first == control && first.raw == ordinary.raw && first.red == 0 && above.raw > 300 && later.red > 0 &&
              second_carrier.raw < 200 && second_carrier.red == 0 && cursor(mother.context()) == cursor(plain.context()),
          "identical genuine draws isolate original strict low-red suppression, with high red, late cast and a distinct actual native threshold separately tested");
    trade(slow,Action::Skip,0,2,true);
    trade(alt,Action::Skip,0,2,true);
    trade(alt,Action::Skip,0,2,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"actual independently blocked red and incurred fixed companion reach the same legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"successful clone retains the actual low-red block and its original lifetime");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto swapped = trade(*sibling,Action::ChoosePet,1,0,false);
    CHECK(swapped.raw > 0 && swapped.red == swapped.raw,"actual new caster loses the prior epoch's reduction closure");
    const Exact alternate(other);
    for (const auto [slot,block] : std::array{std::pair{0,true},std::pair{1,false},std::pair{2,false}}) {
        const Exact before(direct.context());
        const auto hit = trade(*fork,Action::Skip,0,slot,block);
        if (slot == 1) CHECK(hit.raw < 300 && hit.red == 300,"real floor-before-BLOCK equality is not strictly below 300");
        before.matches(direct.context(),"actual cloned blocks or red do not advance the independent original state");
        const auto ref = trade(direct,Action::Skip,0,slot,block);
        CHECK(hit == ref,"matched original finite-PP attacks preserve actual raw, landed red and fixed");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, timing buckets, timers, RNG and tape agree");
        parked.matches(root,"continuation of copied strict block cannot advance the original battle");
        alternate.matches(other,"genuinely switched caster stays independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
