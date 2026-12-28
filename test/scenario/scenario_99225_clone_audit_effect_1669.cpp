// Real 28289 [1669,971,81,843]. The live roster scales all six stages
// deterministically, with the original typed record and all three co-carriers.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kCast = 28289, kAttack = 10037;
constexpr int kKey = 1016690000, kHealth = 12000;
constexpr unsigned kSeed = 2234u;

std::array<SeerRobot, 2> fixture(bool reserve) {
    const auto caster = scenario::make_pet(1,"lineup caster",{kCast,kAttack,kAttack,kAttack,kAttack},200,130,kHealth);
    const auto other = scenario::make_pet(2,"lineup reserve",{kAttack,kAttack,kAttack,kAttack,kAttack},200,130,kHealth);
    const auto target = scenario::make_pet(3,"lineup target",{kAttack,kAttack,kAttack,kAttack,kAttack},150,130,kHealth);
    const auto fresh_target = scenario::make_pet(4,"lineup target reserve",{kAttack,kAttack,kAttack,kAttack,kAttack},150,130,kHealth);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve ? other : empty,empty,empty,empty,empty}),
            SeerRobot({target,fresh_target,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void inspect(const Skills& skill) {
    const auto& hit = skill.effectBranches().at(SkillExecResult::HIT);
    CHECK(skill.id == kCast && skill.type == SkillType::Attribute && skill.accuracy == 95 && skill.must_hit &&
              skill.maxPP == 5 && skill.priority == 0 && skill.carryEffects.empty() && hit.size() == 4,
          "use full original five-PP 28289 without adjusting hit, priority or co-carriers");
    const std::array<std::vector<int>,4> expected {{{kOwner,kFoe,1,50}, {kOwner,kFoe,4,3,2},
                                                  {kOwner,kFoe,2}, {kOwner,kFoe,2,2}}};
    constexpr std::array ids {1669,971,81,843};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == expected[i] && !e.args.extra &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e),
              "preserve every original native clause in DB order");
    }
}

void stages(const BattleContext& ctx,int amount) {
    for (int i = 0; i < 6; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i],amount,"1669 retains all six actual roster-scaled stages");
        CHECK_EQ(ctx.ability_levels[kFoe][i],0,"the original target does not receive any stage gain");
    }
}

void record(const BattleContext& ctx,int alive,int amount,int uses) {
    const std::array expected {alive,amount,1,50,uses};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto actual = battle_int_slot(ctx,kKey+static_cast<int>(i));
        CHECK(actual && *actual == expected[i],"1669 clone preserves the actual typed lineup audit record at slot " << i);
    }
}

void turn(auto& game,Action action,int slot,Action foe = Action::Skip,int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,action,slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"genuine choices advance exactly one round");
}

void opening(Source& game,int alive) {
    const auto& ctx = game.context();
    const auto& skill = pet(ctx,kOwner).skills[0];
    inspect(skill);
    const auto rng = ctx.rng().state();
    const auto draws = ctx.rng().draw_count();
    stages(ctx,0);
    CHECK(!battle_int_slot(ctx,kKey+4),"live cast starts without an old record");
    turn(game,Action::SelectSkill,0);
    CHECK(skill.pp == 4 && ctx.rng().state() == rng && ctx.rng().draw_count() == draws,
          "true attribute cast spends finite PP but no chance roll for lineup scaling");
    stages(ctx,alive);
    record(ctx,alive,alive,1);
    for (const int id : {971,81,843}) {
        bool found = false;
        for (const auto& [_, sides] : ctx.skills_effects.all()) {
            for (const auto& [key, node] : sides[kOwner]) {
                if (node.source_id_ == id && node.getEffect()->id == id) found = true;
            }
        }
        CHECK(found,"real co-carrier remains in its original skill bucket: " << id);
    }
    std::cout << "1669: live=" << alive << " actual stage=" << ctx.ability_levels[kOwner][0]
              << " draws=" << draws << std::endl;
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round,label << ": raw timers differ");
    }
};

void test() {
    Source mother(fixture(true),kSeed), direct(fixture(true),kSeed), solo(fixture(false),kSeed);
    opening(mother,2);
    opening(direct,2);
    opening(solo,1);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"the same original lineup cast independently produces matching state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    record(replay,2,2,1);
    stages(replay,2);
    parked.matches(replay,"the fork preserved the real lineup record, stages and all other co-carriers");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1,Action::SelectSkill);
    CHECK(other.on_stage[kOwner] == 1 && pet(other,kOwner).hp() < kHealth &&
              other.seerRobot[kOwner].elfPets[0].skills[0].pp == 4,
          "a real alternative switch makes the opposing hit land on a different actual pet");
    stages(other,0);
    const Exact alternate(other);
    for (const int slot : {1,0}) {
        const Exact before(direct.context());
        const auto foe_action = slot == 1 ? Action::SelectSkill : Action::ChoosePet;
        const int foe_slot = slot == 1 ? 0 : 1;
        turn(*fork,Action::SelectSkill,slot,foe_action,foe_slot);
        before.matches(direct.context(),"fork cannot advance the independent battle");
        turn(direct,Action::SelectSkill,slot,foe_action,foe_slot);
        Exact(direct.context()).matches(replay,"matching real choices preserve stages, record, HP, PP, timers, RNG and tape");
        stages(replay,slot == 1 ? 2 : 4);
        record(replay,2,2,slot == 1 ? 1 : 2);
        parked.matches(root,"matching replay does not rewrite the original live roster or record");
        alternate.matches(other,"matching replay does not touch the switched sibling");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
