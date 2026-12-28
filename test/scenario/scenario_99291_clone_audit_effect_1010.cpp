// Full popular 31664 retains actual 1285 PP loss and native 1156 death watch.
// Only genuine previous boost removal gives the 1010 next-round additive amp.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1010, kAttack = 0;
constexpr int kFull = 31664, kShort = 30149, kChance = 33671, kBoost = 20010, kBasic = 10037;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kFull,kShort,kChance,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual next-round amp caster",party,200,220,6800);
    const auto reserve = scenario::make_pet(1,"actual next-round amp reserve",party,200,220,6800);
    const auto foe = scenario::make_pet(2,"actual positive stage target",{kBoost,kBasic,kBasic,kBasic,kBasic},150,180,7500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* active(const BattleContext& ctx,int start,int pct) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *node.getEffect();
        const auto cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect.logic;
        CHECK(!found && node.owner() == kOwner && node.source_id_ == kEffect && node.getTriggerState() == kTiming &&
                  node.scope_ == EffectScope::ON_STAGE && !node.once_ && node.getRegisteredRound() == start && node.getDurationRounds() == 1 &&
                  e.logic == cast && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector({kOwner,kFoe,1,pct}) &&
                  e.args.owned_vec_offsets == std::vector({0}) && e.args.owned_vec_sizes == std::vector({4}),
              "original next-round bridge retains its true owner, scope, source, duration, epoch and full owned operands");
        found = &node;
    }
    return found;
}

int death_watch(const BattleContext& ctx) {
    int handle = -1;
    for (const auto& [id,w] : ctx.event_center_.watchers()) {
        CHECK(handle < 0 && w.type == EventType::EVENT_DEATH && w.owner == kOwner && w.scope_ == WatcherScope::TEAM &&
                  w.once && w.duration_rounds == 0 && w.clone_copyable && w.fn,"the unchanged full-carrier 1156 watcher remains independently registered");
        handle = id;
    }
    return handle;
}

void prepare(Source& game,bool boosted) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,4,{0,100,2});
    CHECK(move.id == kBoost && move.must_hit && move.maxPP == 15,"usable authentic earlier Attack setup retains original finite PP");
    const auto rng = cursor(ctx);
    const int pp = move.pp, round = ctx.roundCount;
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,boosted ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && rng == cursor(ctx) && ctx.ability_levels[kFoe][kAttack] == (boosted ? 2 : 0) &&
              pp-move.pp == int(boosted),"genuine positive level precedes the clear, or empty control advances without it");
}

int cast(Source& game,int slot,bool boosted,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int pct = std::array{150,100,50}[slot];
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        const auto ids = std::array{kEffect,1285,1156};
        const auto args = std::array{std::vector{kOwner,kFoe,1,150},std::vector{kOwner,kFoe,2},std::vector{kOwner,kFoe}};
        CHECK(hit.size() == ids.size(),"full popular carrier keeps all three original clauses");
        for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                             EffectFactory::is_clone_audited(hit[i].effect),
                                                         "original effect order, complete arguments and native audited winners remain intact");
    } else check_native(move,kEffect,{1,pct});
    CHECK(move.id == (std::array{kFull,kShort,kChance}[slot]) && move.type == (slot == 0 ? SkillType::Special : SkillType::Physical) &&
              move.maxPP == (slot == 0 ? 5 : 20) && move.priority == (slot == 0 ? 0 : 3) && move.power == (slot == 0 ? 160 : 85) &&
              move.must_hit == (slot == 0) && move.accuracy == (slot == 1 ? 100 : 95) && move.carryEffects.empty(),
          "true original accuracy, priority, finite PP and full cast branches are not weakened");
    const int pp = move.pp, round = ctx.roundCount, hp = pet(ctx,kFoe).hp();
    const int old_hp = pet(ctx,kOwner).hp();
    std::array<int,5> old_pp{};
    for (int i=0; i<5; ++i) old_pp[i] = pet(ctx,kFoe).skills[i].pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (!move.must_hit) CHECK((witness.next()%100 >= move.accuracy) == miss,"natural accuracy controls whether the true removal runs");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const bool removed = boosted && !miss;
    const int dealt = hp-pet(ctx,kFoe).hp();
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && ctx.ws.damage_add_pct[kOwner] == 0 && (dealt > 0) == !miss &&
              dealt == ctx.ws.guard_detect_damage[kFoe] && pet(ctx,kOwner).hp() == old_hp &&
              ctx.ability_levels[kFoe][kAttack] == (boosted && miss ? 2 : 0) && bool(active(ctx,round+1,pct)) == removed &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"genuine clear opens next-round-only AMP without amplifying its own real hit");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 0;
    }),int(removed),"successful native clear has the genuine positive-loss ledger event");
    for (int i=0; i<5; ++i) CHECK_EQ(pet(ctx,kFoe).skills[i].pp,old_pp[i]-(slot == 0 ? 2 : 0),
                                   "actual same-turn nonlethal 1285 companion remains fully effective");
    CHECK((death_watch(ctx) > 0) == (slot == 0),"full native carrier retains 1156 without spuriously restoring PP or HP on a nonlethal hit");
    return dealt;
}

struct Hit { int base,red; bool operator==(const Hit&) const = default; };

Hit strike(auto& game,int pct) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[3];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"real base red witness has no independent amplifier");
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next();
    submit(game,kOwner,Action::SelectSkill,3);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int base = ctx.ws.guard_detect_damage[kFoe], red = hp-pet(ctx,kFoe).hp();
    CHECK_EQ(red,base*(100+pct)/100,"1010 copied next-round node amplifies the actual landed red");
    CHECK(ctx.roundCount == round+1 && ctx.ws.damage_add_pct[kOwner] == pct && ctx.ws.damage_add_extra_mul[kOwner][0] == 0 &&
              red > 0 && pp-move.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "original additive AMP is separate from AMP_EXTRA and never introduces a natural draw");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"original additive calculation pays actual red to the original target");
    std::cout << "1010: round=" << round << " amp=" << pct << " base=" << base << " red=" << red << std::endl;
    return {base,red};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), empty(fixture(),1234u), smaller(fixture(),1234u), missed(fixture(),14u);
    for (auto* g : {&mother,&direct,&smaller,&missed}) prepare(*g,true);
    prepare(empty,false);
    const int opening = cast(mother,0,true), ref = cast(direct,0,true), none = cast(empty,0,false);
    cast(smaller,1,true);
    cast(missed,2,true,true);
    CHECK(opening == ref && opening == none && strike(smaller,100).red > 0 && cursor(mother.context()) == cursor(empty.context()),
          "original direct clear is separate from current red; actual independent lower-percent carrier enables a different future AMP");
    const auto& root = mother.context();
    const int handle = death_watch(root);
    const Exact parked(root);
    parked.matches(direct.context(),"independent real clear and intact co-carriers give exactly the same live checkpoint");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(active(replay,2,150) && death_watch(replay) == handle,"clone retains the real AMP bridge as well as the original death watcher identity");
    parked.matches(replay,"actual original node, finite PP debit and unchanged nominal death watch survive materialization");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !active(other,2,150) && death_watch(other) == handle && cursor(other) == cursor(root),
          "genuine caster replacement invalidates only the actual on-stage AMP and retains the independent TEAM watcher");
    const auto alternate_red = strike(*sibling,0);
    const Exact alternate(other);
    for (int pct : {150,0}) {
        const Exact before(direct.context());
        const auto actual = strike(*fork,pct);
        const auto baseline = strike(empty,0);
        CHECK(actual.base == baseline.base && (pct ? actual.red > baseline.red && alternate_red == baseline : actual == baseline),
              "same natural variance distinguishes the actual AMP from missing clear, true replacement and true expiry");
        before.matches(direct.context(),"copied live next-round AMP cannot advance independent play");
        const auto expected = strike(direct,pct);
        CHECK(actual == expected,"independent real AMP and expiration produce equal actual HP loss");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, levels, raw timers, buckets, RNG and tape agree");
        parked.matches(root,"copy of native future AMP never advances the parked source");
        alternate.matches(other,"actual alternative creature and watcher remain separately parked");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
