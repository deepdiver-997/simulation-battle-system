// Full popular 28777 preserves its separate 599 physical reduction.
// Standalone authentic Attribute and attack carriers expose original hit gating.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 106, kFull = 28777, kWard = 20933, kAttack = 16528;
constexpr int kUnforced = 10163, kCertain = 10140, kPhysical = 10037;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot,2> fixture(bool late=false) {
    const auto party = std::array{kFull,kWard,kAttack,kPhysical,kPhysical};
    const auto own = scenario::make_pet(1,"actual special-miss caster",party,late ? 140 : 230,220,6900);
    const auto reserve = scenario::make_pet(1,"actual unguarded replacement",party,230,220,6900);
    const auto foe = scenario::make_pet(2,"actual special or physical opponent",{kUnforced,kCertain,kPhysical,kPhysical,kPhysical},180,180,8000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* active(const BattleContext& ctx,int start,int duration) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *node.getEffect();
        const auto cast = pet(ctx,kOwner).skills[1].effectBranches().at(SkillExecResult::HIT).front().effect.logic;
        CHECK(!found && node.owner() == kOwner && node.source_id_ == kEffect && !node.once_ && node.scope_ == EffectScope::ON_STAGE &&
                  node.getTriggerState() == kTiming && node.getRegisteredRound() == start && node.getDurationRounds() == duration &&
                  e.logic == cast && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector({kOwner,kFoe}) &&
                  e.args.owned_vec_offsets == std::vector({0}) && e.args.owned_vec_sizes == std::vector({2}),
              "live original MOVE_RIGHT node retains owner, stage epoch, window, identical native identity and owned operands");
        found = &node;
    }
    return found;
}

bool physical_window(const BattleContext& ctx) {
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.getEffectId() == 599 && !node.isExpired(ctx.roundCount) && node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return true;
    }
    return false;
}

struct Hit { int dealt,incoming,pre_mitigation,accuracy; bool operator==(const Hit&) const = default; };

Hit turn(auto& game,Action own,int slot,int fo, bool suppress,bool reduced,bool cast_miss=false) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& foe = pet(ctx,kFoe);
    const auto& move = caster.skills[slot];
    const auto& incoming = foe.skills[fo];
    if (own == Action::SelectSkill) {
        if (slot == 0) {
            const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
            CHECK(hit.size() == 2 && hit[0].effect.id == 599 && hit[1].effect.id == kEffect &&
                      hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,2,0,100}) &&
                      hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,2}) &&
                      EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),
                  "full popular Attribute preserves the original physical reduction and separate special miss clause in order");
        } else check_native(move,kEffect,{slot == 1 ? 2 : 1});
        CHECK(move.id == (std::array{kFull,kWard,kAttack}[slot]) && move.type == (slot == 2 ? SkillType::Physical : SkillType::Attribute) &&
                  move.maxPP == (slot == 1 ? 5 : 20) && move.priority == (slot == 2 ? 2 : 0) && move.must_hit == (slot == 1) &&
                  move.accuracy == (slot == 0 ? 95 : 100) && move.carryEffects.empty(),"original skill keeps finite PP, genuine accuracy and order");
    }
    if (fo == 0) check_native(incoming,33,{});
    CHECK(incoming.id == (std::array{kUnforced,kCertain,kPhysical}[fo]) && incoming.must_hit == (fo != 0) && incoming.accuracy == 100 &&
              incoming.type == (fo == 2 ? SkillType::Physical : SkillType::Special),"real unforced, must-hit, and physical controls keep their native flags");
    const int round = ctx.roundCount, hp = target.hp(), old_hp = caster.hp(), foe_hp = foe.hp();
    const int pp = move.pp, opp_pp = incoming.pp;
    const bool later_cast = own == Action::SelectSkill && slot != 2 && caster.numericalBase[NumericalPropertyIndex::SPEED] < foe.numericalBase[NumericalPropertyIndex::SPEED];
    SbsRng witness(ctx.rng());
    int ticket = -1;
    const auto roll_foe = [&] {
        if (!incoming.must_hit) ticket = witness.next()%100;
        if (!suppress || incoming.must_hit) witness.next();
    };
    if (later_cast) roll_foe();
    if (own == Action::SelectSkill && !move.must_hit) CHECK((witness.next()%100 >= move.accuracy) == cast_miss,"genuine carrier natural accuracy is unchanged");
    if (own == Action::SelectSkill && slot == 2 && !cast_miss) witness.next();
    if (!later_cast) roll_foe();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,Action::SelectSkill,fo);
    fresh_decision(ctx);
    const int own_red = ctx.ws.raw_attack_damage[kOwner], dealt = hp-target.hp(), before_reduce = ctx.ws.guard_detect_damage[kOwner];
    const bool missed = suppress && !incoming.must_hit;
    CHECK((ctx.ws.skill_exec_result[kFoe] == SkillExecResult::SKILL_INVALID) == missed && (before_reduce == 0) == missed &&
              (dealt == 0) == (missed || reduced),"106 copied original MOVE_RIGHT bridge makes the actual unforced special miss");
    CHECK(ctx.roundCount == round+1 && ctx.ws.hit_rate_mod[kFoe] == (suppress ? 0.0f : 1.0f) &&
              ctx.ws.damage_reduce_mul[kOwner][0] == (reduced ? 100 : 0) && foe_hp-foe.hp() == own_red &&
              pp-move.pp == int(own == Action::SelectSkill) && opp_pp-incoming.pp == 1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual missed action spends original PP but no damage-variance draw, and physical reduction is independent");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == old_hp,
                                        "true replacement is hit in its own HP and invalidates original caster-side protection");
    std::cout << "106: round=" << round << " attacker=" << incoming.id << " ticket=" << ticket << " pre=" << before_reduce
              << " actual red=" << dealt << " outgoing=" << own_red << std::endl;
    return {own_red,dealt,before_reduce,ticket};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), physical(fixture(),1234u), certain(fixture(),1234u),
        late(fixture(true),1234u), attack(fixture(),1234u), missed(fixture(),14u);
    const auto initial = turn(mother,Action::SelectSkill,0,0,true,false);
    const auto original = turn(direct,Action::SelectSkill,0,0,true,false);
    CHECK(initial == original && physical_window(mother.context()),"complete original successful first cast keeps physical companion even on actual special miss");
    turn(physical,Action::SelectSkill,0,2,false,true);
    turn(certain,Action::SelectSkill,1,1,true,false);
    turn(late,Action::SelectSkill,1,0,false,false);
    CHECK(active(late.context(),1,2),"actual later Attribute starts a genuine shifted two-round window");
    turn(late,Action::Skip,0,0,true,false);
    turn(late,Action::Skip,0,1,true,false);
    turn(late,Action::Skip,0,0,false,false);
    CHECK(turn(attack,Action::SelectSkill,2,0,true,false).dealt > 0 && !active(attack.context(),0,1),
          "real priority attacking carrier protects its original one turn without a later live node");
    turn(missed,Action::SelectSkill,0,0,false,false,true);
    CHECK(!active(missed.context(),0,2) && !physical_window(missed.context()),"genuine natural cast miss never arms either clause");
    const auto& root = mother.context();
    CHECK(active(root,0,2),"original popular cast reaches a genuine live mid-battle node");
    const Exact parked(root);
    parked.matches(direct.context(),"independent real prior miss and dual protections reach an exact decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(active(replay,0,2) && physical_window(replay),"true clone includes both originally distinct timed clauses");
    parked.matches(replay,"actual live special avoidance and physical companion remain separate");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto replacement = turn(*sibling,Action::ChoosePet,1,0,false,false);
    CHECK(replacement.incoming > 0 && !active(other,0,2) && !physical_window(other),"real replacement receives ordinary red at its own next legal input");
    const Exact alternate(other);
    for (bool live : {true,false}) {
        const Exact before(direct.context());
        const auto actual = turn(*fork,Action::Skip,0,0,live,false);
        if (live) CHECK(actual.accuracy == replacement.accuracy && actual.incoming == 0,
                        "same natural accuracy ticket misses with genuine bridge, but hits a true replacement");
        before.matches(direct.context(),"real clone action cannot advance direct play");
        const auto expected = turn(direct,Action::Skip,0,0,live,false);
        CHECK(actual == expected,"true forced miss and genuine expiry agree with independent continuation");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, buckets, RNG and complete tape match");
        parked.matches(root,"native missed and landed later skills do not mutate source");
        alternate.matches(other,"actual different replacement remains separately parked");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
