// Complete 17139 proves immediate AMP_EXTRA on landed red. Complete 20187
// and 20259 distinguish original one-tick registration from real future damage.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 53;
constexpr int kAttack = 17139, kTwo = 20187, kOne = 20259, kBasic = 10037;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"original multiplier caster",{kAttack,kTwo,kOne,kBasic,kBasic},220,220,6800);
    const auto foe = scenario::make_pet(2,"original multiplier target",{kBasic,kBasic,kBasic,kBasic,kBasic},150,180,7600);
    const auto reserve = scenario::make_pet(2,"original multiplier replacement",{kBasic,kBasic,kBasic,kBasic,kBasic},150,180,7600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* window(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.getEffectId() != kEffect) continue;
        CHECK(!found && node.owner() == kOwner && node.source_id_ == kEffect,"only the original owner's 53 bridge is in this bucket");
        found = &node;
    }
    return found;
}

struct Hit { int accuracy,base,red; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,int slot,bool doubled,bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot == 0) {
        check_native(move,kEffect,{1,2});
        CHECK(move.id == kAttack && move.type == SkillType::Special && move.power == 150 && move.accuracy == 95 &&
                  !move.must_hit && move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(),
              "complete production attack retains natural accuracy and finite PP");
    } else CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty() && move.maxPP == 20,
                 "ordinary follow-up has no other AMP source");
    const auto& old_pet = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old_pet;
    const int round = ctx.roundCount, hp = target.hp(), old_hp = old_pet.hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = move.must_hit ? -1 : witness.next()%100;
    const bool hit = accuracy < move.accuracy;
    if (hit) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int base = ctx.ws.guard_detect_damage[kFoe], red = hp-target.hp();
    const int extra = hit && doubled ? 100 : 0;
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              ctx.ws.damage_add_extra_mul[kOwner][0] == extra && ctx.ws.damage_add_extra_mul[kOwner][1] == 0 &&
              ctx.ws.raw_attack_damage[kOwner] == base && (red > 0) == hit && red == base*(extra ? 2 : 1),
          "actual native multiplicative slot affects real landed red after the pre-AMP sample, with original PP and natural dice");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),int(hit),"the genuine multiplier changes the actual normal damage event");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old_pet.hp() == old_hp,"true replacement receives its own damage on an independent branch");
    std::cout << "53: attack=" << move.id << " accuracy=" << accuracy << " base=" << base << " real red=" << red << std::endl;
    return {accuracy,base,red};
}

void cast(Source& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& effect = check_native(move,kEffect,{slot == 1 ? 2 : 1,2});
    CHECK(move.id == (slot == 1 ? kTwo : kOne) && move.type == SkillType::Attribute && move.must_hit &&
              move.maxPP == (slot == 1 ? 20 : 30) && move.priority == 0 && move.carryEffects.empty(),
          "both exact nonattacking carriers remain complete");
    const int round = ctx.roundCount, pp = move.pp, hp = pet(ctx,kFoe).hp();
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pet(ctx,kFoe).hp() == hp && pp-move.pp == 1 && cursor(ctx) == rng &&
              ctx.ws.damage_add_extra_mul[kOwner][0] == 100,"true Attribute sets immediate original multiplier without inventing red damage");
    const auto* node = window(ctx);
    if (slot == 1) {
        CHECK(node && node->isExpired(ctx.roundCount) && node->getRegisteredRound() == round && node->getDurationRounds() == 1 &&
                  node->getTriggerState() == kTiming && node->scope_ == EffectScope::ON_STAGE && !node->once_ &&
                  node->valid_id_ == ctx.round_effect_valid_id[kOwner] && node->getEffect()->logic == effect.logic &&
                  node->getEffect()->args.owned_int_args == std::vector({kOwner,kFoe,100}) &&
                  node->getEffect()->args.owned_vec_offsets == std::vector({0}) && node->getEffect()->args.owned_vec_sizes == std::vector({3}),
              "original duration-minus-one bridge is still physically present with intact metadata, but already expired");
    } else CHECK(!node,"the original one-round carrier doesn't register a bridge");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), two(fixture(),1234u), two_direct(fixture(),1234u),
        one(fixture(),1234u), missed(fixture(),14u);
    const auto first = strike(mother,0,true), ref = strike(direct,0,true), miss = strike(missed,0,false);
    CHECK(first == ref && first.base > 0 && first.red == 2*first.base && miss.accuracy == 98 && miss.red == 0,
          "both genuine landed amplification and natural miss use original attack odds and power");
    cast(two,1);
    cast(two_direct,1);
    cast(one,2);
    const Exact parked_window(two.context());
    auto window_copy = two.clone();
    const auto* copied_window = window(window_copy->context());
    CHECK(copied_window && copied_window->isExpired(window_copy->context().roundCount) &&
              copied_window->getRegisteredRound() == window(two.context())->getRegisteredRound(),
          "53 clone retains the original expired bridge and its exact registration round");
    parked_window.matches(window_copy->context(),"clone retains physically present original expired duration-minus-one node without reviving it");
    const auto win = strike(*window_copy,3,false), win_ref = strike(two_direct,3,false), single = strike(one,3,false);
    CHECK(win == win_ref && win == single && !window(window_copy->context()),
          "true next attack is unamplified and consumed expired bridge exactly as the original single-round control");
    Exact(two_direct.context()).matches(window_copy->context(),"independent real two-round carrier continuation matches exact inactive-window behavior");
    parked_window.matches(two.context(),"real inactive-window continuation does not change source");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual doubled red reaches same fresh choice");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.damage_add_extra_mul[kOwner][0],100,"53 clone retains the actual immediate red multiplier");
    parked.matches(replay,"actual native multiply input and landed red survive materialization");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    strike(*sibling,3,false,true);
    const Exact alternate(other);
    for (int index : {3,0}) {
        const Exact before(direct.context());
        const auto actual = strike(*fork,index,index == 0);
        before.matches(direct.context(),"copied attack cannot advance independent play");
        const auto expected = strike(direct,index,index == 0);
        CHECK(actual == expected,"same natural roll repeats the exact genuine red calculation");
        Exact(direct.context()).matches(replay,"real HP, finite PP, stages, raw timers, buckets, RNG and tape agree");
        parked.matches(root,"actual red damage cannot advance source checkpoint");
        alternate.matches(other,"true switched target remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
