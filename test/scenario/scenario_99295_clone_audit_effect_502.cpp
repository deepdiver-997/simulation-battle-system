// Full popular 24300 keeps six native stages, its heal and its red AMP.
// The genuine round-end cut is separate and uses the actual current target maximum.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 502, kFull = 24300, kAttack = 37154;
constexpr int kBasic = 10037, kSupport = 20065, kWound = 20343, kMax = 7200;
constexpr State kTiming = State::BATTLE_ROUND_END;

std::array<SeerRobot,2> fixture() {
    const auto own = scenario::make_pet(1,"actual round-end cut caster",{kFull,kAttack,kBasic,kSupport,kBasic},200,220,kMax);
    const auto party = std::array{kWound,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"original affected target",party,140,180,8000);
    const auto reserve = scenario::make_pet(2,"new actual larger target",party,140,180,9600);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* active(const BattleContext& ctx,int start) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *node.getEffect();
        const auto cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[3].effect.logic;
        CHECK(!found && node.owner() == kOwner && node.source_id_ == kEffect && node.getTriggerState() == kTiming &&
                  node.scope_ == EffectScope::ON_STAGE && node.getRegisteredRound() == start && node.getDurationRounds() == 3 &&
                  !node.once_ && e.logic == cast && EffectFactory::is_clone_audited(e) &&
                  e.args.owned_int_args == std::vector({kOwner,kFoe,3,4}) && e.args.owned_vec_offsets == std::vector({0}) &&
                  e.args.owned_vec_sizes == std::vector({4}),"actual round-end cut has original timing, owned operands and stage lifetime");
        found = &node;
    }
    return found;
}

void wound(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,28,{5});
    const int pp = move.pp;
    SbsRng witness(ctx.rng());
    witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(move.id == kWound && pp-move.pp == 1 && pet(ctx,kOwner).hp() == kMax-kMax/5 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"earlier genuine pure pink gives the native heal companion real missing HP");
}

void open(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto ids = std::array{585,57,776,kEffect};
    const auto args = std::array{std::vector{kOwner,kFoe,1,1,1,1,1,1},std::vector{kOwner,kFoe,4,3},
                                 std::vector{kOwner,kFoe,2},std::vector{kOwner,kFoe,3,4}};
    CHECK(move.id == kFull && move.type == SkillType::Attribute && move.must_hit && move.maxPP == 5 && move.priority == 0 &&
              move.carryEffects.empty() && hit.size() == ids.size(),"complete popular original Attribute remains present with every native clause");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                         EffectFactory::is_clone_audited(hit[i].effect),"exact native order, real payloads and companion winners are intact");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    for (int slot=0; slot<6; ++slot) CHECK_EQ(ctx.ability_levels[kOwner][slot],1,"true original complete carrier applies every native stage gain");
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && pet(ctx,kFoe).hp() == hp && pet(ctx,kOwner).hp() == kMax &&
              active(ctx,round) && cursor(ctx) == rng,"original live round-end bridge coexists with actual heal but no red or cut during the opening Attribute");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == kMax/5; }),
             1,"whole original carrier's heal actually refills its earlier wound");
}

struct Hit { int fixed,red,amp; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,int slot,int fixed,bool swap=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& old = pet(ctx,kFoe);
    const auto& foe = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    if (slot == 1) {
        check_native(move,kEffect,{3,4});
        CHECK(move.id == kAttack && !move.must_hit && move.accuracy == 95 && move.maxPP == 5 && move.priority == 0 &&
                  move.type == SkillType::Physical && move.power == 140,"real standalone attacking carrier preserves genuine hit and finite PP");
    } else if (slot == 2) CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty(),"true ordinary attack has no independent end-of-round cut");
    else check_native(move,4,{5,100,1});
    const int round = ctx.roundCount, hp = foe.hp(), old_hp = old.hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (!move.must_hit) CHECK((witness.next()%100 >= move.accuracy) == miss,"actual attacking carrier uses original natural hit gate");
    if (!miss && slot != 3) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);
    const int base = ctx.ws.guard_detect_damage[kFoe], amp = int(ctx.ws.damage_add_pct[kOwner]);
    const int red = base*(100+amp)/100;
    CHECK_EQ(hp-foe.hp()-red,fixed,"502 copied round-end bridge debits the actual current target maximum fraction");
    CHECK(ctx.roundCount == round+1 && ctx.ws.raw_attack_damage[kOwner] == base && (red > 0) == (slot != 3 && !miss) &&
              pp-move.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"native outgoing red and independent fixed loss preserve original usage and natural RNG");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == fixed;
    }),int(fixed > 0),"genuine round-end fixed HP has its own real event independent of the ordinary amplified red");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp,"real enemy replacement changes the max-HP base without altering old target");
    std::cout << "502: round=" << round << " red=" << red << " amp=" << amp << " fixed=" << fixed << std::endl;
    return {fixed,red,amp};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), attack(fixture(),1234u), missed(fixture(),14u);
    CHECK(strike(attack,1,2000).red > 0 && active(attack.context(),0),"actual attacking carrier pays its genuine fixed cut in the original opening round");
    strike(missed,1,0,false,true);
    CHECK(!active(missed.context(),0),"actual natural attack miss never registers the window");
    wound(mother);
    wound(direct);
    open(mother);
    open(direct);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"genuine popular carrier opens its actual cut and related clauses independently");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(active(replay,1),"successful clone holds actual original round-end cut entry");
    parked.matches(replay,"round-end clone retains genuine original stage, prior heal and timing information");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto alternate_hit = strike(*sibling,2,2400,true);
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const int slot = i == 1 ? 3 : 2, amount = i == 0 ? 2000 : 0;
        const auto actual = strike(*fork,slot,amount);
        if (i == 0) CHECK(actual.red == alternate_hit.red && actual.amp == 100 && actual.fixed != alternate_hit.fixed && cursor(replay) == cursor(other),
                          "preserved native 776 doubles real red independently of different targets' native 502 max-HP cuts");
        before.matches(direct.context(),"actual copied fixed loss cannot advance direct live choice");
        const auto expected = strike(direct,slot,amount);
        CHECK(actual == expected,"real native attack, no-red Attribute and natural expiry agree independently");
        Exact(direct.context()).matches(replay,"actual HP, PP, levels, raw timers, timing buckets, RNG and full tape match");
        parked.matches(root,"copy never changes original window, stages or HP history");
        alternate.matches(other,"real new larger target remains an independent outcome");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
