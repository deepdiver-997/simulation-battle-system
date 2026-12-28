// True 24450 and 28773 retain the original probabilistic and guaranteed
// red-only BLOCK, distinct from pink and from the attack's own natural rolls.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kProb = 24450, kSure = 28773, kPlain = 20232, kMixed = 19781, kPurePink = 28849, kBasic = 10037;
constexpr int kMax = 7300;

std::array<SeerRobot,2> fixture(bool plain_after=false) {
    const auto moves = std::array{kProb,kSure,kPlain,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"chance block caster",moves,plain_after ? 100 : 200,220,kMax);
    const auto reserve = scenario::make_pet(2,"chance block reserve",moves,190,220,kMax);
    const auto foe = scenario::make_pet(3,"chance block probe",{kMixed,kPurePink,kBasic,kBasic,kBasic},140,180,7600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
struct Hit { int raw,red,pink,roll; bool operator==(const Hit&) const = default; };

Hit trade(auto& game,Action own,int slot,int foe_slot,int rate,bool miss=false) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& move = caster.skills[slot];
    const auto& attack = pet(ctx,kFoe).skills[foe_slot];
    const bool plain = own == Action::SelectSkill && slot == 2;
    if (own == Action::SelectSkill) {
        if (plain) check_native(move,63,{});
        else if (slot == 0) check_native(move,525,{2,30});
        else check_native(move,525,{3,100});
        CHECK(move.id == (slot == 0 ? kProb : slot == 1 ? kSure : kPlain) && move.type == SkillType::Attribute &&
                  move.must_hit == (slot == 0) && move.accuracy == (slot == 1 ? 95 : 100) &&
                  move.maxPP == (slot == 2 ? 20 : 10) && move.priority == 0 && move.carryEffects.empty(),
              "retain genuine original complete Attributes, including distinct natural hit and finite PP");
    }
    if (foe_slot == 0) check_native(attack,93,{100,250});
    if (foe_slot == 1) check_native(attack,28,{2});
    CHECK(attack.must_hit && attack.id == (foe_slot == 0 ? kMixed : foe_slot == 1 ? kPurePink : kBasic),"genuine incoming red, mixed or pure pink probe stays original");
    const int hp = target.hp(), old_hp = caster.hp(), pp = move.pp, opp_pp = attack.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (own == Action::SelectSkill && slot == 1) CHECK((witness.next()%100 >= move.accuracy) == miss,"authentic guaranteed-probability carrier retains unforced accuracy");
    if (foe_slot != 1) witness.next();
    const int roll = foe_slot != 1 && rate > 0 && rate < 100 ? witness.next()%100 : -1;
    if (plain) witness.next();  // Actual later clean 20232 matches the original stream without installing a damage entry.
    const bool blocked = foe_slot != 1 && (rate >= 100 || (roll >= 0 && roll < rate));
    const int pink = foe_slot == 0 ? 250 : foe_slot == 1 ? kMax/2 : 0;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int raw = ctx.ws.raw_attack_damage[kFoe], red = hp-target.hp()-pink;
    CHECK_EQ(red,blocked ? 0 : raw,"525 copied real probabilistic BLOCK suppresses the natural successful red and only red");
    CHECK((raw > 0) == (foe_slot != 1) && ctx.roundCount == round+1 && move.pp == pp-int(own == Action::SelectSkill) &&
              attack.pp == opp_pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "real red, actual pure or mixed pink, finite PP and guarded conditional chance draws are exact");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == old_hp,"actual caster switch changes only its target and invalidates original block epoch");
    if (plain) CHECK(ctx.is_second_mover(kOwner) && ctx.plugin_storage.empty(),"real later plain 20232 performs no feedback or damage-pipeline registration");
    for (auto kind : {DamageKind::NORMAL,foe_slot == 1 ? DamageKind::PERCENT_VALUE : DamageKind::FIXED}) {
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
                   e.damage_kind == int(kind) && e.amount == (kind == DamageKind::NORMAL ? red : pink);
        }),int(kind == DamageKind::NORMAL ? red > 0 : pink > 0),"exact original landed red stays separate from physical pink");
    }
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_ATTACK_BLOCKED && e.actor == kFoe && e.target == kOwner;
    }),int(blocked || foe_slot == 1),"true blocked red emits the generic event; real pure Attribute emits it even without a damage window");
    std::cout << "525: round=" << round << " incoming=" << attack.id << " rate=" << rate << " roll=" << roll
              << " raw=" << raw << " red=" << red << " pink=" << pink << std::endl;
    return {raw,red,pink,roll};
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
    Source mother(fixture(),65u), direct(fixture(),65u), no_window(fixture(true),65u), failed(fixture(),1234u),
        sure(fixture(),65u), missed(fixture(),14u), pure_no_window(fixture(),65u);
    const auto first = trade(mother,Action::SelectSkill,0,0,30), same = trade(direct,Action::SelectSkill,0,0,30),
        plain = trade(no_window,Action::SelectSkill,2,0,0), nonproc = trade(failed,Action::SelectSkill,0,0,30),
        sure_first = trade(sure,Action::SelectSkill,1,0,100), miss = trade(missed,Action::SelectSkill,1,0,0,true);
    CHECK(first == same && first.red == 0 && first.roll == 9 && first.raw == plain.raw && plain.red == plain.raw &&
              cursor(mother.context()) == cursor(no_window.context()) && nonproc.roll == 52 && nonproc.red == nonproc.raw &&
              sure_first.red == 0 && sure_first.roll == -1 && miss.red == miss.raw,
          "actual 30 percent proc/failure, matched default, genuine 100 percent with no extra chance and original natural cast miss all verified");
    const auto pure = trade(sure,Action::Skip,0,1,100), bare_pink = trade(pure_no_window,Action::Skip,0,1,0);
    CHECK(pure == bare_pink && pure.pink == kMax/2 && pure.raw == 0 && pure.roll == -1,
          "actual pure pink takes no block roll and emits the same generic zero-red event with or without a window");
    trade(sure,Action::Skip,0,0,100);
    trade(sure,Action::Skip,0,2,0);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independently sampled real first block and pink reach the same actual decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"actual sampled opening result and native closure survive admitted decision");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto replacement = trade(*sibling,Action::ChoosePet,1,0,0);
    CHECK(replacement.raw == replacement.red && replacement.pink == 250,"actual switched-in pet no longer has the active previous caster block");
    const Exact alternate(other);
    for (int i : {1,2,3}) {
        const Exact before(direct.context());
        const auto next = trade(*fork,Action::Skip,0,i == 3 ? 2 : 0,i == 1 ? 30 : 0);
        if (i == 1) CHECK(next.raw == replacement.raw && next.roll == 7 && next.red == 0,"same natural red before the actual block and real next independent success");
        before.matches(direct.context(),"real copied block cannot advance independent continuation");
        const auto expected = trade(direct,Action::Skip,0,i == 3 ? 2 : 0,i == 1 ? 30 : 0);
        CHECK(next == expected,"true matched combat reproduces chance, pink and red exactly including exclusive expiry");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"copied real block cannot affect original source");
        alternate.matches(other,"real alternate unblocked target stays independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
