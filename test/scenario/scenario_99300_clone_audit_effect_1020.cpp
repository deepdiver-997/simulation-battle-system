// Complete popular 26556 keeps genuine healing/pink and priority companions.
// Original all-stage gain doubles only against no positive opponent stage.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kFull = 26556, kOther = 25044, kWound = 20343;
constexpr int kPlus = 20010, kMinus = 20002, kBasic = 10037, kFast = 11043, kMax = 7200;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kFull,kOther,kBasic,kMinus,kBasic};
    const auto own = scenario::make_pet(1,"actual conditional all-stage caster",party,210,220,kMax);
    const auto reserve = scenario::make_pet(1,"actual fresh unstaged replacement",party,210,220,kMax);
    const auto foe = scenario::make_pet(2,"actual positive-stage or neutral target",{kWound,kPlus,kFast,kBasic,kBasic},150,180,8000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void prepare(Source& game,int stage) {
    const auto& ctx = game.context();
    if (stage > 0) {
        const auto& move = pet(ctx,kFoe).skills[1];
        check_native(move,4,{0,100,2});
        CHECK(move.id == kPlus && move.must_hit,"real prior native positive level comes from genuine unmodified boost");
        submit(game,kOwner,Action::Skip);
        submit(game,kFoe,Action::SelectSkill,1);
    } else if (stage < 0) {
        const auto& move = pet(ctx,kOwner).skills[3];
        check_native(move,5,{0,100,-1});
        CHECK(move.id == kMinus && !move.must_hit && move.accuracy == 100,"actual genuine negative stage comes from original Growl and its natural hit");
        submit(game,kOwner,Action::SelectSkill,3);
        submit(game,kFoe,Action::Skip);
    } else {
        submit(game,kOwner,Action::Skip);
        submit(game,kFoe,Action::Skip);
    }
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][0],stage,"actual prior target stage agrees without writing engine storage");
    const auto& wound = pet(ctx,kFoe).skills[0];
    check_native(wound,28,{5});
    CHECK(wound.id == kWound && !wound.must_hit && wound.accuracy == 100 && wound.maxPP == 20,
          "actual source of opening heal room remains a genuine finite pure pink skill");
    SbsRng witness(ctx.rng());
    witness.next();
    const int pp = wound.pp;
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(pet(ctx,kOwner).hp() == kMax-kMax/5 && ctx.ability_levels[kFoe][0] == stage && pp-wound.pp == 1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"real wound and target boost are established before the native full cast");
}

void open(Source& game,int slot,int delta) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto ids = std::array{1020,532,843};
    const auto args = std::array{std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,4,3},std::vector{kOwner,kFoe,2,slot == 0 ? 2 : 1}};
    CHECK(move.id == (slot == 0 ? kFull : kOther) && move.type == SkillType::Attribute && move.must_hit &&
              move.accuracy == (slot == 0 ? 95 : 100) && move.maxPP == 5 && move.priority == 0 && move.carryEffects.empty() && hit.size() == ids.size(),
          "both complete genuine carriers retain true hit metadata and all three original clauses");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                         EffectFactory::is_clone_audited(hit[i].effect),"actual original native order, owned arguments and all audited companion identities are intact");
    const auto before = std::to_array(ctx.ability_levels[kOwner]);
    const int pp = move.pp, round = ctx.roundCount, own_hp = pet(ctx,kOwner).hp(), hp = pet(ctx,kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int restored = pet(ctx,kOwner).hp()-own_hp;
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && restored == kMax/5 && hp-pet(ctx,kFoe).hp() == restored &&
              cursor(ctx) == rng,"authentic 532 companion heals the actual preexisting wound and pays equal pink on genuine Attribute use");
    for (int stat=0; stat<6; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat],before[stat]+delta,"native real 1020 increments all six slots based on genuinely present opponent boost");
        CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
            return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == stat && e.level_delta == delta;
        }),1,"actual six original boost applications are present in native stage ledger");
    }
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::PERCENT_VALUE) && e.amount == restored;
    }),1,"original heal-equal pink companion remains separate from native stages");
}

struct Hit { int red,incoming,healed; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,bool counter,bool first,int priority,bool healing) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    const auto& foe = pet(ctx,kFoe).skills[2];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty() &&
              foe.id == kFast && foe.must_hit && foe.priority == 1,"real native ordinary red and +1 opposing attack demonstrate order and stage differences");
    const int round = ctx.roundCount, hp = pet(ctx,kOwner).hp(), target_hp = pet(ctx,kFoe).hp(), pp = move.pp, foe_pp = foe.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next();
    if (counter) witness.next();
    submit(game,kOwner,Action::SelectSkill,2);
    submit(game,kFoe,counter ? Action::SelectSkill : Action::Skip,counter ? 2 : 0);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner], incoming = ctx.ws.raw_attack_damage[kFoe];
    const int healed = healing ? std::min(kMax/3,kMax-hp+(!first ? incoming : 0)) : 0;
    CHECK(ctx.roundCount == round+1 && red > 0 && (incoming > 0) == counter && hp-pet(ctx,kOwner).hp() == incoming-healed &&
              target_hp-pet(ctx,kFoe).hp() == red+healed && ctx.is_second_mover(kOwner) != first &&
              ctx.ws.preemptive_level[kOwner] == priority && pp-move.pp == 1 && foe_pp-foe.pp == int(counter) &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual red, genuine native prior order, separate healed pink and finite PP have exact independent accounts");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == healed;
    }),int(healed > 0),"actual co-carrier restoration occurs without replacing native stat evidence");
    std::cout << "1020: round=" << round << " order=" << priority << " red=" << red << " incoming=" << incoming << " heal=" << healed << std::endl;
    return {red,incoming,healed};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), boosted(fixture(),1234u), lowered(fixture(),1234u);
    prepare(mother,0);
    prepare(direct,0);
    prepare(boosted,2);
    prepare(lowered,-1);
    open(mother,0,2);
    open(direct,0,2);
    open(boosted,0,1);
    open(lowered,1,2);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"genuine independent neutral-target cast gives identical doubled stages and original companions");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][0],2,"1020 clone retains genuine doubled Attack when the original opponent lacks boosts");
    parked.matches(replay,"actual six doubled stages, real companion healing and timed priority copied together");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][0] == 0 && cursor(other) == cursor(root),
          "real alternate caster leaves previous six boosts and original action support behind");
    const auto alternate_hit = strike(*sibling,false,true,0,false);
    const auto single = strike(boosted,true,true,2,true);
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        const bool live = i<2;
        const Exact before(direct.context());
        const auto actual = strike(*fork,true,live,live ? 2 : 0,true);
        if (i == 0) CHECK(actual.red > single.red && single.red > alternate_hit.red,
                        "same natural first attacking variance gives real distinct +2, +1 and swapped unboosted red");
        before.matches(direct.context(),"actual copied stages and order cannot advance independent play");
        const auto expected = strike(direct,true,live,live ? 2 : 0,true);
        CHECK(actual == expected,"actual stages, red, priority expiry and remaining recovery reproduce independently");
        Exact(direct.context()).matches(replay,"real HP, PP, stages, raw timers, timing buckets, RNG and complete tape match");
        parked.matches(root,"true copied attack cannot change the original authentic boost state");
        alternate.matches(other,"true different replacement remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
