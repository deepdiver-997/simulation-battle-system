// Real 32457 [1232,986:50] reverses a genuine Attack drop and independently
// grows red damage only as first mover, in the extra multiplicative slot.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 32457, kGrowl = 20002, kHeal = 20309, kBasic = 10037;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture(bool fast) {
    const auto owner = scenario::make_pet(1,"first red caster",{kMove,kBasic,kBasic,kBasic,kBasic},fast ? 210 : 90,200,6800);
    const auto foe = scenario::make_pet(2,"first red target",{kGrowl,kHeal,kBasic,kBasic,kBasic},140,140,6400);
    const auto reserve = scenario::make_pet(3,"first red reserve",{kGrowl,kHeal,kBasic,kBasic,kBasic},140,140,6400);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void check_carrier(const Skills& move) {
    const auto& branches = move.effectBranches();
    const auto& hit = branches.at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 95 &&
              move.must_hit && move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f &&
              move.carryEffects.empty() && branches.size() == 1 && hit.size() == 2,
          "complete 32457 has its original damage, hit, selection and finite PP");
    const std::array expected {std::vector{kOwner,kFoe}, std::vector{kOwner,kFoe,50}};
    constexpr std::array ids {1232,986};
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& effect = hit[i].effect;
        CHECK(effect.id == ids[i] && effect.args.owned_int_args == expected[i] && !effect.args.extra &&
                  EffectFactory::is_clone_audited(effect) && !Skills::is_parsed_unit_effect(effect),
              "both complete original native clauses remain in DB order");
    }
}

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real choice pair reaches the next decision");
}

void growl(Source& game) {
    const auto& ctx = game.context();
    check_carrier(pet(ctx,kOwner).skills[0]);
    const auto& skill = pet(ctx,kFoe).skills[0];
    check_native(skill,5,{0,100,-1});
    const int pp = skill.pp;
    turn(game,Action::Skip,0,Action::SelectSkill,0);
    CHECK(skill.pp == pp-1 && ctx.ability_levels[kOwner][0] == -1 && ctx.ability_levels[kFoe][0] == 0,
          "the real co-carrier receives an authentic enabling Attack drop");
}

struct Hit {
    int variance, raw, landed;
    bool operator==(const Hit&) const = default;
};

Hit impact(auto& game,int own_slot,int extra,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[own_slot];
    const int target_slot = swap ? 1 : ctx.on_stage[kFoe];
    const auto& target = ctx.seerRobot[kFoe].elfPets[target_slot];
    const auto& heal = target.skills[1];
    check_native(heal,43,{3});
    CHECK(heal.must_hit && heal.id == kHeal && move.must_hit,"real healing and chosen attack preserve must-hit without other dice");
    if (own_slot == 0) check_carrier(move);
    const int pp = move.pp, heal_pp = heal.pp, hp = target.hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int variance = 217 + witness.next()%39;
    turn(game,Action::SelectSkill,own_slot,swap ? Action::ChoosePet : Action::SelectSkill,1);
    CHECK(move.pp == pp-1 && heal.pp == heal_pp-int(!swap) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              !ctx.crit_happened[kOwner] && ctx.on_stage[kFoe] == target_slot,
          "finite original skills and a single unforced variance reach the expected real target");
    const auto& ledger = ctx.last_landed_hit[kFoe][target_slot];
    const Hit hit {variance,ctx.ws.raw_attack_damage[kOwner],ledger.amount};
    CHECK(ledger.valid && ledger.actor == kOwner && ledger.kind == int(DamageKind::NORMAL) &&
              hit.raw > 0 && hit.landed == hit.raw*(100+extra)/100,
          "the extra multiplication alone changes original red damage by the exact expected amount");
    CHECK(std::ranges::equal(ctx.ws.damage_add_extra_mul[kOwner],std::array{extra,0,0,0}) &&
              ctx.ws.damage_add_pct[kOwner] == 0.0f && ctx.ws.damage_add_flat[kOwner] == 0,
          "only the authentic first-mover path fills the extra slot; the additive channel stays neutral");
    CHECK_EQ(hp-target.hp(),hit.landed-(swap ? 0 : ctx.ws.last_heal_amount[kFoe]),
             "the later or earlier genuine heal reconciles independently with the red hit");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.amount == hit.landed && e.damage_kind == int(DamageKind::NORMAL);
    }),1,"the original red damage is landed and emitted exactly once");
    std::cout << "986: skill=" << move.id << " extra=" << extra << " variance=" << variance
              << " raw=" << hit.raw << " red=" << hit.landed << " heal=" << ctx.ws.last_heal_amount[kFoe] << std::endl;
    return hit;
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
    Source mother(fixture(true),kSeed), direct(fixture(true),kSeed), second(fixture(false),kSeed);
    for (auto* game : {&mother,&direct,&second}) growl(*game);
    const auto first = impact(mother,0,50);
    CHECK(first == impact(direct,0,50),"same-seed independent opening really lands the same extra damage");
    const auto late = impact(second,0,0);
    for (auto* game : {&mother,&direct,&second}) {
        CHECK(game->context().ability_levels[kOwner][0] == 1 && game->context().ability_levels[kFoe][0] == -1,
              "the complete real 1232 reverses and mirrors the same stages even when 986 does not fire");
    }
    CHECK(first.variance == late.variance && first.raw == late.raw && first.landed == late.landed*3/2 &&
              cursor(mother.context()) == cursor(second.context()),"only genuine move order changes the damage at identical natural variance");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original post-hit decision matches the real boosted state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.damage_add_extra_mul[kOwner][0],50,"986 clone preserves the genuine nonzero extra multiplier");
    CHECK_EQ(replay.last_landed_hit[kFoe][0].amount,first.landed,"retained ledger still reports actual amplified red");
    parked.matches(replay,"actual stage mirror, damage, PP, RNG and tape survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    impact(*sibling,1,0,true);
    CHECK(other.on_stage[kFoe] == 1 && other.ability_levels[kFoe][0] == 0 && other.ability_levels[kOwner][0] == 1,
          "an actual different skill against a switched target neither mirrors nor inherits the finished multiplier");
    const Exact alternate(other);
    for (const int slot : {0,1}) {
        const Exact before(direct.context());
        const auto result = impact(*fork,slot,slot == 0 ? 50 : 0);
        before.matches(direct.context(),"actual replay cannot advance the independent match");
        CHECK(result == impact(direct,slot,slot == 0 ? 50 : 0),"matching genuine selected skills land the same red");
        Exact(direct.context()).matches(replay,"matching full HP, PP, stages, raw timers, buckets, RNG and tape");
        parked.matches(root,"replay cannot write the source's old damage channel");
        alternate.matches(other,"replay cannot change the sibling's actual replacement");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
