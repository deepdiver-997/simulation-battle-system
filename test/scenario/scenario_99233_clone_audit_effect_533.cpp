// Real 34409 and 28833 clear both sides' live positive and negative
// stages. A natural attack miss leaves the same original stages intact.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kHit = 34409, kAttr = 28833, kBoost = 20001, kGrowl = 20002, kBasic = 10037;
constexpr unsigned kSeed = 1234u, kMiss = 2u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"both-stage caster",{kHit,kAttr,kBoost,kGrowl,kBasic},200,250,6500);
    const std::array<int,5> moves{kBoost,kGrowl,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"both-stage target",moves,140,230,6500);
    const auto reserve = scenario::make_pet(3,"both-stage reserve",moves,140,230,6700);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot=0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual inputs complete the expected round");
}

void seed_stages(Source& game) {
    const auto& ctx = game.context();
    for (auto [side,slot] : {std::pair{kOwner,2},std::pair{kFoe,0}}) {
        check_native(pet(ctx,side).skills[slot],4,{1,100,1});
        check_native(pet(ctx,side).skills[slot+1],5,{0,100,-1});
    }
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,2,Action::SelectSkill,0);
    turn(game,Action::SelectSkill,3,Action::SelectSkill,1);
    for (int side : {kOwner,kFoe}) {
        CHECK(ctx.ability_levels[side][0] == -1 && ctx.ability_levels[side][1] == 1,
              "genuine opposing Growls and genuine self attributes leave both actual stage signs");
    }
    CHECK_EQ(ctx.rng().draw_count(),draws+2,"original Growl accuracy accounts for exactly two genuine draws");
}

int clear(Source& game,bool lands,bool attribute=false) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kOwner).skills[int(attribute)];
    check_native(skill,533,{});
    CHECK(skill.id == (attribute ? kAttr : kHit) && skill.type == (attribute ? SkillType::Attribute : SkillType::Special) &&
              skill.power == (attribute ? 0 : 120) && skill.accuracy == 95 && skill.priority == 0 &&
              skill.maxPP == (attribute ? 40 : 10) && skill.must_hit == attribute && skill.carryEffects.empty(),
          "authentic complete clearing skill retains original category, hit, finite PP and lack of extra clauses");
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx,kFoe).hp(), pp = skill.pp;
    SbsRng witness(ctx.rng());
    const int roll = attribute ? -1 : witness.next()%100;
    CHECK((roll < skill.accuracy) == lands,"unforced original chance distinguishes the miss from the real clear");
    if (lands && !attribute) (void)witness.next();
    turn(game,Action::SelectSkill,int(attribute),Action::Skip);
    CHECK(skill.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"original finite PP and natural hit/variance consumption");
    const int red = lands && !attribute ? ctx.ws.raw_attack_damage[kOwner] : 0;
    CHECK((!lands || attribute || red > 0) && pet(ctx,kFoe).hp() == hp-red,"the actual attacking carrier lands separate real red");
    for (int side : {kOwner,kFoe}) {
        CHECK(ctx.ability_levels[side][0] == (lands ? 0 : -1) && ctx.ability_levels[side][1] == (lands ? 0 : 1),
              "genuine clear removes both actual signs from both sides, with a natural miss removing neither");
        for (int stat : {0,1}) {
            CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
                return e.type == EventType::EVENT_STAT_CHANGED && e.target == side && e.stat_index == stat &&
                       e.level_delta == (stat == 0 ? 1 : -1);
            }),int(lands),"both exact stage resets appear on the actual state tape");
        }
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == side && e.amount == 1 && e.stat_loss_kind == 0;
        }),int(lands),"only the genuine positive stage clear emits the original lost-boost event");
    }
    std::cout << "533: skill=" << skill.id << " roll=" << roll << " clear=" << lands << " red=" << red << std::endl;
    return red;
}

int hit(auto& game,bool swap=false) {
    const auto& ctx = game.context();
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : pet(ctx,kFoe);
    const int before = target.hp(), pp = pet(ctx,kOwner).skills[4].pp;
    const auto draws = ctx.rng().draw_count();
    turn(game,Action::SelectSkill,4,swap ? Action::ChoosePet : Action::Skip,swap ? 1 : 0);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(red > 0 && target.hp() == before-red && pet(ctx,kOwner).skills[4].pp == pp-1 && ctx.rng().draw_count() == draws+1,
          "real following ordinary hit consumes the copied physical Attack view and red variance");
    return red;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), missed(fixture(),kMiss), attribute(fixture(),kSeed);
    for (auto* game : {&mother,&direct,&missed,&attribute}) seed_stages(*game);
    const int old_attack = mother.context().ability_levels[kOwner][0];
    const int opening = clear(mother,true);
    CHECK_EQ(clear(direct,true),opening,"independent genuine full clear yields the same real red");
    CHECK_EQ(clear(missed,false),0,"a natural miss does not reach either side's live stages");
    CHECK_EQ(clear(attribute,true,true),0,"the other actual carrier clears both but has no red hit");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual stages and post-hit decisions match");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    parked.matches(replay,"the actual bilateral clear, nonzero red and paid finite PP survived cloning");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    hit(*sibling,true);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root,kFoe).hp(),
          "the actual different roster slot takes the following red independently");
    const Exact switched(other);
    for (int r=0; r<2; ++r) {
        const Exact before(direct.context());
        const int red = hit(*fork);
        before.matches(direct.context(),"following replay hit cannot advance independent play");
        const int straight = hit(direct);
        CHECK_EQ(red,straight,"533 replay consumes the actual cleared Attack stage in following red");
        Exact(direct.context()).matches(replay,"actual following HP, PP, abilities, raw timers, RNG and tape agree");
        parked.matches(root,"following actions preserve the source's real status and hit");
        switched.matches(other,"following actions do not advance the actually different target");
    }
    CHECK_EQ(old_attack,-1,"the eliminated real physical stage was not a default zero");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
