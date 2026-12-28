// Full 26824 and 17171 block actual high normal red only above their
// original strict threshold. 16864 tests equality after the real FLOOR.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 26824, kShort = 17171, kDefault = 20232, kMixed = 19781, kFloor = 16864, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kMove,kShort,kDefault,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"high red block caster",moves,200,220,6900);
    const auto reserve = scenario::make_pet(2,"high red block reserve",moves,190,220,6900);
    auto foe = scenario::make_pet(3,"high red block probe",{kMixed,kFloor,kBasic,kBasic,kBasic},140,420,7800);
    foe.numericalBase[NumericalPropertyIndex::PHYSICAL_ATTACK] = foe.numericalProperties[NumericalPropertyIndex::PHYSICAL_ATTACK] = 140;
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
struct Hit { int raw,red,pink; bool operator==(const Hit&) const = default; };

Hit trade(auto& game,Action own,int slot,int foe_slot,bool expect_block,bool miss=false) {
    const auto& ctx = game.context();
    const auto& original = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : original;
    const auto& chosen = original.skills[slot];
    const auto& foe = pet(ctx,kFoe).skills[foe_slot];
    if (own == Action::SelectSkill) {
        if (slot == 0) check_native(chosen,741,{3,300});
        else if (slot == 1) check_native(chosen,741,{2,280});
        else check_native(chosen,63,{});
        CHECK(chosen.id == (slot == 0 ? kMove : slot == 1 ? kShort : kDefault) && chosen.type == (slot == 1 ? SkillType::Special : SkillType::Attribute) &&
                  chosen.must_hit == (slot == 1) && chosen.accuracy == (slot == 2 ? 100 : 95) && chosen.priority == 0 &&
                  chosen.maxPP == (slot == 0 ? 10 : slot == 1 ? 5 : 20) && chosen.carryEffects.empty(),"full original native thresholds and true plain before-hit comparison retain authentic accuracy and PP");
    }
    if (foe_slot == 0) check_native(foe,93,{100,250});
    if (foe_slot == 1) check_native(foe,447,{300});
    CHECK(foe.id == (foe_slot == 0 ? kMixed : foe_slot == 1 ? kFloor : kBasic),"actual incoming genuine high red, exact floor or low red carrier");
    const int hp = target.hp(), old_hp = original.hp(), pp = chosen.pp, opp_pp = foe.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (own == Action::SelectSkill && !chosen.must_hit) CHECK((witness.next()%100 >= chosen.accuracy) == miss,"real ward uses natural original accuracy");
    if (own == Action::SelectSkill && slot == 1) witness.next();
    if (!foe.must_hit) CHECK(witness.next()%100 < foe.accuracy,"actual floor carrier naturally lands at original accuracy");
    witness.next();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int raw = ctx.ws.raw_attack_damage[kFoe], pink = foe_slot == 0 ? 250 : 0;
    const int red = hp-target.hp()-pink, prior = foe_slot == 1 ? std::max(raw,300) : raw;
    CHECK_EQ(red,expect_block ? 0 : prior,"741 copied strict high-red BLOCK suppresses genuine above-threshold red only");
    CHECK(raw > 0 && ctx.roundCount == round+1 && foe.pp == opp_pp-1 && chosen.pp == pp-int(own == Action::SelectSkill) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"whole native true red and mixed fixed retain real HP, finite PP and untouched natural RNG");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && original.hp() == old_hp,"genuine switched recipient takes independent damage after invalidating the original closure");
    for (const auto kind : {DamageKind::NORMAL,DamageKind::FIXED}) {
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
                   e.damage_kind == int(kind) && e.amount == (kind == DamageKind::NORMAL ? red : pink);
        }),int(kind == DamageKind::NORMAL ? red > 0 : pink > 0),"exact real normal and fixed events remain separate across native BLOCK");
    }
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ATTACK_BLOCKED && e.actor == kFoe && e.target == kOwner;
    }),int(expect_block),"actual above-threshold zeroing yields real blocked red, not a synthetic ticket");
    std::cout << "741: round=" << round << " raw=" << raw << " pre-block=" << prior << " red=" << red << " fixed=" << pink << std::endl;
    return {raw,red,pink};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), plain(fixture(),1234u), short_guard(fixture(),1234u),
        below(fixture(),1234u), missed(fixture(),14u);
    const auto first = trade(mother,Action::SelectSkill,0,0,true), ref = trade(direct,Action::SelectSkill,0,0,true),
        ordinary = trade(plain,Action::SelectSkill,2,0,false), short_open = trade(short_guard,Action::SelectSkill,1,0,true),
        low = trade(below,Action::SelectSkill,0,2,false), miss = trade(missed,Action::SelectSkill,0,0,false,true);
    CHECK(first == ref && first.raw > 300 && first.raw == ordinary.raw && ordinary.raw == ordinary.red &&
              first.red == 0 && short_open.raw > 280 && low.raw < 300 && low.red == low.raw && miss.red == miss.raw &&
              cursor(mother.context()) == cursor(plain.context()),"actual high versus low red, genuine shorter threshold and natural ward miss are distinguished");
    trade(short_guard,Action::Skip,0,0,true);
    trade(short_guard,Action::Skip,0,0,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"actual matched high-red zeroing and fixed HP debit reach same legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"actual high-red closure and prior blocked history survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto replacement = trade(*sibling,Action::ChoosePet,1,0,false);
    CHECK(replacement.raw > 300 && replacement.red == replacement.raw,"actual switch loses original specific on-stage BLOCK and takes full high red");
    const Exact alternate(other);
    for (const auto [slot,block] : std::array{std::pair{0,true},std::pair{1,false},std::pair{0,false}}) {
        const Exact before(direct.context());
        const auto next = trade(*fork,Action::Skip,0,slot,block);
        if (slot == 1) CHECK(next.raw < 300 && next.red == 300,"actual floor value equal to threshold is not strictly above");
        before.matches(direct.context(),"successful clone cannot advance independent high-red battle");
        const auto control = trade(direct,Action::Skip,0,slot,block);
        CHECK(next == control,"actual original high-red versus exact-boundary or expiry outcomes match");
        Exact(direct.context()).matches(replay,"real HP, finite PP, raw timers, levels, buckets, RNG and tape agree");
        parked.matches(root,"actual continued high-red block cannot change parked source");
        alternate.matches(other,"real replacement high red remains independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
