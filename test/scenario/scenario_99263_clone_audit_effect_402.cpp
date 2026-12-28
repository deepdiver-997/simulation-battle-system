// 13233 and 13338 retain distinct original later-mover fixed values.
// Real attribute choices change order without drawing or adding ordinary red.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kPhysical = 13233, kSpecial = 13338, kBasic = 10037, kAncient = 20050, kWard = 21509;
constexpr int kMax = 6900;

std::array<SeerRobot,2> fixture(bool early=false) {
    const auto owner = scenario::make_pet(1,"late fixed caster",{kPhysical,kSpecial,kBasic,kBasic,kBasic},200,220,6600);
    const auto moves = std::array{kAncient,kWard,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"late fixed target",moves,early ? 150 : 250,180,kMax);
    const auto reserve = scenario::make_pet(3,"late fixed reserve",moves,140,180,kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
struct Hit { int roll,raw,red,fixed; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,bool second=true,bool blocked=false) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[slot];
    const auto& target = pet(ctx,kFoe);
    const auto& other = target.skills[int(blocked)];
    const int amount = slot == 0 ? 30 : 50;
    check_native(own,402,{amount});
    check_native(other,blocked ? 170 : 48,{blocked ? 8 : 5});
    CHECK(own.id == (slot == 0 ? kPhysical : kSpecial) && own.type == (slot == 0 ? SkillType::Physical : SkillType::Special) &&
              own.power == (slot == 0 ? 120 : 100) && own.accuracy == 95 && !own.must_hit && own.priority == 0 &&
              own.maxPP == (slot == 0 ? 10 : 15) && own.carryEffects.empty() && other.must_hit && other.priority == 0,
          "native fixed carriers and independent opposing Attributes retain their original timing, flags and finite PP");
    const int health = target.hp(), pp = own.pp, other_pp = other.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int roll = witness.next()%100;
    const bool hits = roll < own.accuracy;
    if (hits) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::SelectSkill,int(blocked));
    fresh_decision(ctx);
    const int raw = ctx.ws.raw_attack_damage[kOwner], red = hits && !blocked ? raw : 0;
    const int fixed = hits && second && !blocked ? amount : 0;
    CHECK(ctx.roundCount == round+1 && ctx.is_second_mover(kOwner) == second && health-target.hp() == red+fixed &&
              own.pp == pp-1 && other.pp == other_pp-1 && (raw > 0) == hits && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "real order governs only the additional fixed dose; physical HP, red, natural hit and finite PP agree");
    std::vector<int> kinds;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type != (blocked ? EventType::EVENT_DAMAGE_IMMUNED : EventType::EVENT_TAKE_DAMAGE) || e.target != kFoe) return false;
        if (e.damage_kind == int(DamageKind::FIXED)) CHECK_EQ(e.amount,amount,"real fixed event preserves the carrier-specific amount");
        else CHECK(e.damage_kind == int(DamageKind::NORMAL) && e.amount == raw,"normal damage is separate from early added fixed");
        kinds.push_back(e.damage_kind);
        return false;
    });
    std::vector<int> expected;
    if (hits && second) expected.push_back(int(DamageKind::FIXED));
    if (hits) expected.push_back(int(DamageKind::NORMAL));
    CHECK(kinds == expected,"distinct native fixed and normal red outcomes have exact original order and immunity events");
    std::cout << "402: move=" << own.id << " roll=" << roll << " raw=" << raw << " red=" << red
              << " fixed=" << fixed << " second=" << second << " blocked=" << blocked << std::endl;
    return {roll,raw,red,fixed};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), early(fixture(true),1234u),
        shield(fixture(),1234u), missed(fixture(),14u);
    const auto first = cast(mother,0), own = cast(direct,0), no_fixed = cast(early,0,false);
    const auto blocked = cast(shield,0,true,true), miss = cast(missed,0);
    CHECK(first == own && first.fixed == 30 && first.raw == no_fixed.raw && no_fixed.fixed == 0 &&
              blocked.raw == first.raw && blocked.red == 0 && blocked.fixed == 0 && miss.roll == 98 && miss.fixed == 0,
          "actual fixed first complement belongs to genuine second mover and disappears on a real miss or both real immunity tickets");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"same original second action applied the actual independent fixed HP debit");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),kMax-first.red-first.fixed,"402 clone retains the actual second-mover fixed HP loss");
    parked.matches(replay,"real red, fixed, finite PP and independent state survive successful decision cloning");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::Skip);
    submit(*sibling,kFoe,Action::ChoosePet,1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp() && cursor(other) == cursor(root),
          "real switch keeps original damaged target benched, with unchanged stream before the different order");
    const auto against_reserve = cast(*sibling,1,false);
    const Exact alternate(other);
    for (int slot : {1,0}) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,slot);
        before.matches(direct.context(),"real continued copy cannot consume the independent inputs or RNG");
        const auto reference = cast(direct,slot);
        CHECK(actual == reference,"real second-mover attack and carrier-dependent fixed output match");
        if (slot == 1) CHECK(actual.raw == against_reserve.raw && actual.roll == against_reserve.roll && actual.fixed == 50 &&
                             against_reserve.fixed == 0 && cursor(replay) == cursor(other),"same genuine natural rolls and raw red isolate original 50 on only the second mover");
        Exact(direct.context()).matches(replay,"actual continued HP, PP, stages, buckets, raw timers, RNG and tape agree");
        parked.matches(root,"actual repeat fixed hits cannot advance the original decision");
        alternate.matches(other,"true replacement's different move order stays isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
