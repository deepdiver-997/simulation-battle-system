// Real 11000 [28:8] deals native percent-value damage based on the current
// target's maximum HP, not on current HP or on the caster's maximum.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 11000, kWard = 21509, kBasic = 10037;
constexpr int kLead = 6407, kReserve = 8807;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(bool immune=false) {
    const auto owner = scenario::make_pet(1,"one eighth caster",{kMove,kBasic,kBasic,kBasic,kBasic},200,180,7600);
    const auto foe = scenario::make_pet(2,"one eighth target",{kWard,kBasic,kBasic,kBasic,kBasic},immune ? 250 : 140,170,kLead);
    const auto reserve = scenario::make_pet(3,"one eighth reserve",{kWard,kBasic,kBasic,kBasic,kBasic},140,170,kReserve);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
int max_hp(const ElfPet& elf) { return elf.numericalBase[NumericalPropertyIndex::HP]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

struct Hit { int accuracy, variance, red, pink; bool operator==(const Hit&) const = default; };

Hit attack(auto& game,int slot,bool swap=false,bool immune=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int target_slot = swap ? 1 : ctx.on_stage[kFoe];
    const auto& target = ctx.seerRobot[kFoe].elfPets[target_slot];
    if (slot == 0) {
        check_native(move,28,{8});
        CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 160 && move.accuracy == 100 && !move.must_hit &&
                  move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f && move.carryEffects.empty(),
              "full original 11000 has natural accuracy, special red damage and finite PP");
    }
    if (immune) check_native(target.skills[0],170,{8});
    const int hp = target.hp(), limit = max_hp(target), pp = move.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = move.must_hit ? -1 : witness.next()%100;
    CHECK(accuracy < move.accuracy,"actual original accuracy draw is retained even at 100 percent");
    const int variance = 217+witness.next()%39;
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : (immune ? Action::SelectSkill : Action::Skip),swap ? 1 : 0);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && ctx.on_stage[kFoe] == target_slot && move.pp == pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"genuine target, PP and natural hit/variance preserve original execution");
    const int raw = ctx.ws.raw_attack_damage[kOwner], red = immune ? 0 : raw, pink = immune || slot != 0 ? 0 : limit/8;
    CHECK(raw > 0 && hp-target.hp() == red+pink && max_hp(target) == limit,
          "actual red and genuine pink together reduce current HP without ever reducing max HP");
    std::vector<int> kinds;
    const int pink_kind = int(immune ? DamageKind::PERCENT : DamageKind::PERCENT_VALUE);
    count_events(ctx,from,[&](const auto& e) {
        if (e.type != (immune ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE) ||
            e.actor != kOwner || e.target != kFoe) return false;
        if (e.damage_kind == pink_kind) {
            CHECK_EQ(e.amount,limit/8,"actual percent-value event uses the real target maximum, floored by one eighth");
        } else {
            CHECK(e.damage_kind == int(DamageKind::NORMAL) && e.amount == raw,"actual original normal red is a separate later damage event");
        }
        kinds.push_back(e.damage_kind);
        return false;
    });
    CHECK((kinds == (slot == 0 ? std::vector{pink_kind,int(DamageKind::NORMAL)} : std::vector{int(DamageKind::NORMAL)})),
          "original native percent lands before normal red; actual first-mover ward blocks them independently");
    std::cout << "28: target=" << target_slot << " max=" << limit << " old HP=" << hp << " red=" << red << " pink=" << pink << std::endl;
    return {accuracy,variance,red,pink};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and exact RNG draws differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), warded(fixture(true),kSeed);
    const auto first = attack(mother,0), blocked = attack(warded,0,false,true);
    CHECK(first == attack(direct,0) && first.pink == kLead/8 && blocked.pink == 0 && blocked.red == 0 &&
              first.accuracy == blocked.accuracy && first.variance == blocked.variance && cursor(mother.context()) == cursor(warded.context()),
          "same real rolls produce the original distinct damage segments unless actually warded");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual percent debit plus usual red yield the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kLead-first.red-first.pink,"28 clone preserves the actual one-eighth maximum-HP debit");
    parked.matches(replay,"genuine HP debit, finite PP, separate events and actual RNG all copy exactly");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto replacement = attack(*sibling,0,true);
    CHECK(other.on_stage[kFoe] == 1 && replacement.pink == kReserve/8 &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "real different target recalculates percentage using its own non-divisible max HP; old target stays parked");
    const Exact alternate(other);
    for (const int slot : {0,1}) {
        const Exact before(direct.context());
        const auto result = attack(*fork,slot);
        before.matches(direct.context(),"the true branch attack cannot advance independent straight play");
        CHECK(result == attack(direct,slot),"real matching chosen moves are identical in all actual damage components");
        if (slot == 0) CHECK(result.red == replacement.red && result.pink == first.pink && cursor(replay) == cursor(other),
                             "same original variance: wounded same max takes same pink; different max takes more pink");
        Exact(direct.context()).matches(replay,"same real HP, PP, abilities, raw timers, timing buckets, tape and RNG");
        parked.matches(root,"later true moves cannot spend original HP state");
        alternate.matches(other,"later true moves cannot advance the isolated actual reserve");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
