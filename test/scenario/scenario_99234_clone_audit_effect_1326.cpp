// Real 26428 [1326,191,693,843] doubles five stat increments when a real
// ordinary shield has a nonzero remainder. Accuracy is not one of the five.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 26428, kShield = 20059, kWeak = 10004, kBasic = 10037;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const std::array<int,5> moves{kMove,kShield,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"shield boost caster",moves,200,210,6300);
    const auto reserve = scenario::make_pet(2,"shield boost reserve",moves,200,210,6600);
    const auto foe = scenario::make_pet(3,"shield boost target",{kWeak,kBasic,kBasic,kBasic,kBasic},140,70,6600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real selected actions lead to the next legal round");
}

int prepare(Source& game,bool shielded) {
    const auto& ctx = game.context();
    const auto& elf = pet(ctx,kOwner);
    const auto& skill = elf.skills[1];
    check_native(skill,49,{50});
    CHECK(skill.id == kShield && skill.must_hit && elf.shield_bank_.total() == 0,"the original shield carrier and empty pre-cast bank are real");
    const int hp = elf.hp(), pp = skill.pp;
    turn(game,shielded ? Action::SelectSkill : Action::Skip,1,Action::SelectSkill);
    const int red = ctx.ws.raw_attack_damage[kFoe];
    const int remaining = shielded ? 50-red : 0;
    CHECK(red > 0 && red < 50 && elf.shield_bank_.total() == remaining && elf.hp() == hp-(shielded ? 0 : red) &&
              skill.pp == pp-int(shielded),"real weak red partially consumes the actual ordinary shield, or wounds the unshielded caster");
    return remaining;
}

void stages(const BattleContext& ctx,int expected) {
    for (int s=0; s<5; ++s) CHECK_EQ(ctx.ability_levels[kOwner][s],expected,"actual 1326 five-dimensional stages");
    CHECK_EQ(ctx.ability_levels[kOwner][5],0,"original 1326 leaves Accuracy unchanged");
}

void boost(auto& game,int prior,bool doubled) {
    const auto& ctx = game.context();
    const auto& elf = pet(ctx,kOwner);
    const auto& skill = elf.skills[0];
    const auto& hit = skill.effectBranches().at(SkillExecResult::HIT);
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.accuracy == 100 && skill.must_hit && skill.priority == 0 &&
              skill.maxPP == 5 && skill.carryEffects.empty() && hit.size() == 4,"use all original 26428 attributes and four native clauses");
    const std::array ids {1326,191,693,843};
    const std::array expected {std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,4},
                               std::vector{kOwner,kFoe,2,100},std::vector{kOwner,kFoe,2,2}};
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == expected[i] && !e.args.extra &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e),"all original native parameters are kept in DB order");
    }
    const int pp = skill.pp, shield = elf.shield_bank_.total();
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    CHECK((shield > 0) == doubled,"the branch actually has the intended ordinary shield remainder before the gate");
    stages(ctx,prior);
    turn(game,Action::SelectSkill,0);
    CHECK(skill.pp == pp-1 && elf.shield_bank_.total() == shield && cursor(ctx) == rng,
          "authentic attribute costs PP but not shield, hit, or random chance draws");
    const int bonus = doubled ? 2 : 1;
    stages(ctx,prior+bonus);
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index >= 0 &&
               e.stat_index < 5 && e.level_delta == bonus;
    }),5,"all five true increments appear on the same cast's actual tape");
    std::cout << "1326: slot=" << ctx.on_stage[kOwner] << " remaining=" << shield << " prior=" << prior << " bonus=" << bonus << std::endl;
}

int hit(auto& game) {
    const auto& ctx = game.context();
    const int hp = pet(ctx,kFoe).hp(), pp = pet(ctx,kOwner).skills[2].pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,2);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(red > 0 && pp-1 == pet(ctx,kOwner).skills[2].pp && ctx.rng().draw_count() == draws+1 &&
              ctx.last_landed_hit[kFoe][0].amount == red,"actual red uses the copied Attack and intact 693 co-carrier plus original variance");
    return red;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": exact raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), bare(fixture(),kSeed);
    const int shield = prepare(mother,true);
    CHECK_EQ(prepare(direct,true),shield,"the genuine red hit leaves the same independent shield remainder");
    CHECK_EQ(prepare(bare,false),0,"real no-shield choice leaves the true counterfactual without a shield");
    boost(mother,0,true);
    boost(direct,0,true);
    boost(bare,0,false);
    const auto& root = mother.context();
    CHECK(cursor(root) == cursor(bare.context()),"both original attribute paths are deterministic at the same natural cursor");
    const Exact parked(root);
    parked.matches(direct.context(),"independent ordinary shield and actual doubled stages reach the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kOwner).shield_bank_.total(),shield,"real partial shield remains available after cloning");
    parked.matches(replay,"all genuine stages, co-carriers and original shield remainder survive the fork");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1);
    boost(*sibling,0,false);
    CHECK(other.on_stage[kOwner] == 1 && other.seerRobot[kOwner].elfPets[0].shield_bank_.total() == shield,
          "the genuine new active slot does not borrow the original caster's shield");
    const Exact alternate(other);
    const int actual = hit(*fork);
    parked.matches(direct.context(),"actual cloned Attack damage did not advance independent play");
    const int same = hit(direct);
    CHECK_EQ(actual,same,"1326 cloned doubled Attack governs the next real red hit");
    Exact(direct.context()).matches(replay,"real follow-up red, HP, PP, stages, timers, buckets, RNG and tape match");
    boost(*fork,2,true);
    boost(direct,2,true);
    Exact(direct.context()).matches(replay,"actual shielded recast reaches the same real four stages and windows");
    parked.matches(root,"source real shield and stages remain parked");
    alternate.matches(other,"the alternate replacement's genuine one-step boost remains parked");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
