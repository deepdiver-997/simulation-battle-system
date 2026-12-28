// Original 21790 opens a three-round all-category red reduction window.
// Original 17052 additionally witnesses natural hit/chance separation.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kSure = 21790, kChance = 17052, kPhysical = 10037, kSpecial = 10013, kMixed = 32514;
constexpr int kMax = 7800, kFoeMax = 8000;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot,2> fixture(bool second=false) {
    const auto moves = std::array{kSure,kChance,kPhysical,kSpecial,kPhysical};
    const auto owner = scenario::make_pet(1,"half caster",moves,200,220,kMax);
    const auto reserve = scenario::make_pet(2,"half reserve",moves,190,220,kMax);
    const auto foe = scenario::make_pet(3,"half target",{kPhysical,kSpecial,kMixed,kPhysical,kPhysical},second ? 250 : 140,180,kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* live(const BattleContext& ctx) {
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.source_id_ == 127 && !node.isExpired(ctx.roundCount) && node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void shape(const BattleContext& ctx,int start,int rounds,EffectFn fn) {
    const auto* n = live(ctx);
    CHECK(n && n->getRegisteredRound() == start && n->getDurationRounds() == rounds && n->getTriggerState() == kTiming &&
              n->owner() == kOwner && n->scope_ == EffectScope::ON_STAGE && !n->once_,"actual original priority-time recovery of the 127 reduction slot retains its duration and scope");
    const auto& e = *n->getEffect();
    CHECK((e.id == 127 && e.logic == fn && e.args.owned_int_args == std::vector{kOwner,kFoe,rounds,2,50} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5} &&
           EffectFactory::is_clone_audited(e) && !e.args.extra),"owned original all-category half-damage tick remains tied to native winner identity");
}

struct Hit { int raw,red,pink; bool operator==(const Hit&) const = default; };

Hit take(auto& game,Action own,int foe_slot,bool half,int owner_slot=0) {
    const auto& ctx = game.context();
    const int target_slot = own == Action::ChoosePet ? owner_slot : ctx.on_stage[kOwner];
    const auto& original = pet(ctx,kOwner);
    const auto& target = ctx.seerRobot[kOwner].elfPets[target_slot];
    const auto& move = pet(ctx,kFoe).skills[foe_slot];
    const int hp = target.hp(), old_hp = original.hp(), pp = move.pp, round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    if (!move.must_hit) CHECK(witness.next()%100 < move.accuracy,"real opposing attack passed original accuracy");
    witness.next();
    const auto from = ctx.tape_.samples().size();
    if (foe_slot == 2) check_native(move,1082,{300,30});
    CHECK(move.id == (foe_slot == 0 ? kPhysical : foe_slot == 1 ? kSpecial : kMixed) &&
              move.type == (foe_slot == 1 ? SkillType::Special : SkillType::Physical),"actual original opposing category and mixed attack are intact");
    submit(game,kOwner,own,owner_slot);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int raw = ctx.ws.guard_detect_damage[kOwner], pink = foe_slot == 2 ? kFoeMax*30/100 : 0;
    const int red = half ? raw/2 : raw;
    CHECK_EQ(hp-target.hp()-pink,red,"127 cloned original all-category window halves the actual red HP loss");
    CHECK(ctx.ws.damage_reduce_mul[kOwner][0] == (half ? 50 : 0) && raw > 1 && ctx.ws.guard_detect_happened[kOwner] &&
              move.pp == pp-1 && ctx.on_stage[kOwner] == target_slot && ctx.roundCount == round+1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"real reduction slot, physical HP, finite PP and natural RNG draws agree");
    if (own == Action::ChoosePet) CHECK(original.hp() == old_hp,"actual replacement red leaves prior damaged caster untouched");
    std::vector<int> kinds;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.target == kOwner && e.actor == kFoe) {
            if (e.damage_kind == int(DamageKind::PERCENT_VALUE)) CHECK_EQ(e.amount,pink,"original early pink is not halved by the red reduction slot");
            else CHECK(e.damage_kind == int(DamageKind::NORMAL) && e.amount == red,"actual red matches independent guard snapshot times the real reduction factor");
            kinds.push_back(e.damage_kind);
        }
        return false;
    });
    std::vector<int> expected;
    if (pink) expected.push_back(int(DamageKind::PERCENT_VALUE));
    expected.push_back(int(DamageKind::NORMAL));
    CHECK(kinds == expected,"original incoming red and mixed early pink have exact separate physical events");
    std::cout << "127: round=" << round << " incoming=" << move.id << " raw=" << raw << " red=" << red << " pink=" << pink << std::endl;
    return {raw,red,pink};
}

EffectFn open(Source& game,bool second=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto fn = check_native(move,127,{100,3}).logic;
    CHECK(move.id == kSure && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100 &&
              move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(),"complete genuine cast has its unchanged guaranteed hit and finite PP");
    const int pp = move.pp, start = ctx.roundCount;
    take(game,Action::SelectSkill,0,!second);
    CHECK(move.pp == pp-1 && ctx.is_second_mover(kOwner) == second,"genuine relative speed changes opening order, not original move or PP");
    shape(ctx,start+int(second),3,fn);
    return fn;
}

void chance(Source& game,int accuracy,int odds) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[1];
    const auto fn = check_native(move,127,{50,2}).logic;
    CHECK(move.id == kChance && move.type == SkillType::Special && move.power == 120 && move.accuracy == 95 && !move.must_hit &&
              move.maxPP == 15 && move.priority == 0 && move.carryEffects.empty(),"complete real chance carrier retains the independent red attack and finite PP");
    const int start = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    SbsRng witness(ctx.rng());
    CHECK_EQ(witness.next()%100,accuracy,"actual untouched accuracy ticket");
    if (accuracy < move.accuracy) {
        CHECK_EQ(witness.next()%100,odds,"actual single use-time reduction chance is separate from natural accuracy and red variance");
        witness.next();
    }
    submit(game,kOwner,Action::SelectSkill,1);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const bool hit = accuracy < move.accuracy, active = hit && odds < 50;
    CHECK(move.pp == pp-1 && (pet(ctx,kFoe).hp() < hp) == hit && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "real 50 percent attempt neither suppresses red nor consumes draws on genuine miss");
    if (active) shape(ctx,start,2,fn);
    else CHECK(!live(ctx),"actual failed chance or accuracy created no persistent reduction node");
    take(game,Action::Skip,0,active);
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), slower(fixture(true),1234u),
        chosen(fixture(),65u), failed(fixture(),1234u), missed(fixture(),14u);
    const auto fn = open(mother);
    CHECK(open(direct) == fn && open(slower,true) == fn,"the same native winner opens original first and second windows");
    take(slower,Action::Skip,1,true);
    chance(chosen,55,9);
    chance(failed,38,52);
    chance(missed,98,-1);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real half-damage cast reaches the same wound and live bucket");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,0,3,fn);
    parked.matches(replay,"successful admitted clone retains actual reduction and existing wound");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto switched = take(*sibling,Action::ChoosePet,1,false,1);
    CHECK(!live(other),"genuine replacement does not inherit the original active reduction window");
    const Exact alternate(other);
    for (const auto [slot,half] : std::array{std::pair{1,true},std::pair{2,true},std::pair{0,false}}) {
        const Exact before(direct.context());
        const auto actual = take(*fork,Action::Skip,slot,half);
        if (slot == 1) CHECK(actual.raw == switched.raw && actual.red < switched.red && cursor(replay) == cursor(other),"actual replacement takes full special red on the same stream");
        before.matches(direct.context(),"clone does not advance independent legitimate combat");
        CHECK(actual == take(direct,Action::Skip,slot,half),"matched real red and pink outcomes agree exactly");
        if (replay.roundCount < 3) shape(replay,0,3,fn);
        else CHECK(!live(replay),"real three-round duration expires at its original exclusive boundary");
        Exact(direct.context()).matches(replay,"real HP, finite PP, levels, raw timers, buckets, RNG and tape agree");
        parked.matches(root,"clone cannot advance the source's genuine live half window");
        alternate.matches(other,"clone cannot change the replacement's actual unmitigated hit");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
