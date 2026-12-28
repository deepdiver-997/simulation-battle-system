// Complete 30517 clears real positive stages before arming a future crit.
// Its independent 837 debit, recovery and on-stage growth remain intact.
#include "clone_audit_harness.h"
#include "../../resources/burn_trio_runtime.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 652, kMax = 7200;
constexpr int kFull = 30517, kFollow = 10140, kBoost = 20010, kWound = 28849, kBasic = 10037;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kFull,kFollow,kBasic,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual clear-and-critical caster",bar,220,220,kMax);
    const auto alt = scenario::make_pet(1,"actual independent replacement",bar,220,220,kMax);
    const auto foe = scenario::make_pet(2,"actual boost and wound source",{kBoost,kWound,kBasic,kBasic,kBasic},150,180,12800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,alt,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* node(const BattleContext& ctx,int start) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,item] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (item.source_id_ != kEffect || item.isExpired(ctx.roundCount) || item.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *item.getEffect();
        const auto& hit = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT);
        CHECK(!found && e.id == kEffect && item.getTriggerState() == kTiming && item.owner() == kOwner &&
                  item.getRegisteredRound() == start && item.getDurationRounds() == 2 && !item.once_ && item.scope_ == EffectScope::ON_STAGE &&
                  e.logic == hit.front().effect.logic && EffectFactory::is_clone_audited(e) &&
                  e.args.owned_int_args == std::vector({kOwner}) && e.args.owned_vec_offsets == std::vector({0}) && e.args.owned_vec_sizes == std::vector({1}),
              "single real bridge retains original scope, owner, epoch and owned future critical payload");
        found = &item;
    }
    return found;
}

void prepare(Source& game,bool boost) {
    const auto& ctx = game.context();
    check_native(pet(ctx,kFoe).skills[0],4,{0,100,2});
    check_native(pet(ctx,kFoe).skills[1],28,{2});
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,boost ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == 2 && pet(ctx,kOwner).hp() == kMax/2 && ctx.ability_levels[kFoe][0] == (boost ? 2 : 0) && cursor(ctx) == rng,
          "native previous moves create actual wound and distinct positive-stage input with no added draws");
}

int open(Source& game,bool boosted,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(hit.size() == 2 && hit[0].effect.id == kEffect && hit[1].effect.id == 837 &&
              hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,2}) &&
              hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,100,100,300}) &&
              EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),
          "actual popular native carrier retains entire ordered 652 and 837 effect set");
    CHECK(move.id == kFull && move.type == SkillType::Special && move.power == 90 && move.accuracy == 95 && !move.must_hit &&
              move.priority == 3 && move.maxPP == 5 && move.critical_strike_rate == 0 && move.carryEffects.empty(),
          "real popular native attack retains accuracy, finite PP and genuine default crit behavior");
    const int round = ctx.roundCount, self = pet(ctx,kOwner).hp(), target = pet(ctx,kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    CHECK((rng.next()%100 >= move.accuracy) == miss,"actual original natural hit ticket preserves true miss");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    const bool cleared = boosted && !miss;
    const int drained = miss ? 0 : 100;
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && (red > 0) == !miss && !ctx.crit_happened[kOwner] &&
              target-pet(ctx,kFoe).hp() == red+drained && pet(ctx,kOwner).hp()-self == drained &&
              miwen_drain_bonus(pet(ctx,kOwner)) == drained && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "actual original co-carrier pays native separate drain, restores existing wound and grows its genuine typed bonus");
    CHECK(ctx.ability_levels[kFoe][0] == (boosted && !cleared ? 2 : 0) && bool(node(ctx,round+1)) == cleared && ctx.ability_levels[kOwner][0] == 0,
          "only real nonempty clear arms a future critical; original boosts are not transferred");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 0;
    }),int(cleared),"real clearance has its own native entry separate from drain and red damage");
    return red;
}

int strike(auto& game,bool crit) {
    const auto& ctx = game.context();
    const auto& follow = pet(ctx,kOwner).skills[1];
    CHECK(follow.id == kFollow && follow.must_hit && follow.critical_strike_rate == 0 && follow.type == SkillType::Special &&
              follow.maxPP == 5 && follow.effectBranches().empty(),"genuine native special attack has no own critical roll or co-effect");
    const int target = pet(ctx,kFoe).hp(), pp = follow.pp, round = ctx.roundCount;
    SbsRng rng(ctx.rng());
    rng.next();
    submit(game,kOwner,Action::SelectSkill,1);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = target-pet(ctx,kFoe).hp();
    CHECK(ctx.crit_happened[kOwner] == crit && ctx.ws.must_crit[kOwner] == crit && red > 0,
          "652 copied ROUND_START bridge causes an actual original critical hit");
    CHECK(ctx.roundCount == round+1 && pp-follow.pp == 1 && ctx.ws.raw_attack_damage[kOwner] == red &&
              cursor(ctx) == std::pair(rng.state(),rng.draw_count()),"native follow-up only consumes actual variance, deals real red and spends one PP");
    return red;
}

struct Exact {
    nlohmann::json state;
    StateTape tape;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    std::array<std::optional<int>,6> bonus{};

    explicit Exact(const BattleContext& ctx) : state(nlohmann::json::parse(ctx.getFullStateJson())),tape(ctx.tape_),
        raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {
        CHECK(ctx.plugin_storage.empty() && !tape.overflowed(),"no unrelated storage and event tape complete");
        for (int side=0; side<2; ++side) for (int slot=0; slot<6; ++slot) {
            const auto& member = ctx.seerRobot[side].elfPets[slot];
            const auto stored = member.on_stage_storage.find(kMiwenDrainBonusKey);
            const bool present = stored != member.on_stage_storage.end();
            CHECK(member.soulmark_storage.empty() && member.on_stage_storage.size() == (present ? 1u : 0u) &&
                      (!present || side == kOwner),"all roster storage must be exactly the real 837 typed bonus or empty");
            if (present) bonus[slot] = storage_cast<int>(stored->second);
        }
        for (const auto* bucket : {&ctx.skills_effects,&ctx.soul_mark_effects,&ctx.suit_effects,&ctx.passive_effects,&ctx.updater_effects}) {
            auto entries = nlohmann::json::array();
            for (const auto& [timing,sides] : bucket->all()) for (int side=0; side<2; ++side) {
                for (const auto& [key,item] : sides[side]) {
                    const auto& e = *item.getEffect();
                    entries.push_back({int(timing),side,key,e.id,item.owner(),item.source_id_,item.valid_id_,item.once_,int(item.scope_),
                                       item.getRegisteredRound(),item.getDurationRounds(),e.args.owned_int_args,
                                       e.args.owned_vec_offsets,e.args.owned_vec_sizes});
                }
            }
            std::sort(entries.begin(),entries.end());
            state["testBuckets"].push_back({bucket->active_round_count(0),bucket->active_round_count(1),std::move(entries)});
        }
        state.erase("uuid");
    }
    void matches(const BattleContext& ctx,const char* label) const {
        const Exact actual(ctx);
        CHECK(actual.state == state && actual.raw == raw && actual.rng == rng && actual.bonus == bonus,
              label << ": exact state, timers, 837 storage, buckets and RNG match");
        CHECK(actual.tape.samples() == tape.samples() && actual.tape.next_seq() == tape.next_seq(),label << ": full battle tape matches");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), empty(fixture(),1234u), miss(fixture(),14u);
    for (auto* g : {&mother,&direct,&miss}) prepare(*g,true);
    prepare(empty,false);
    CHECK(open(mother,true) == open(direct,true),"two actual native runs produce matching real clears and co-carrier drain");
    open(empty,false);
    open(miss,true,true);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent native clears share exact real window state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(node(replay,3) && miwen_drain_bonus(pet(replay,kOwner)) == 100,"real copied critical bridge and on-stage drain bonus are distinct");
    parked.matches(replay,"original future crit and real on-stage bonus survive clone admission");
    auto sibling = mother.clone();
    const auto& alternative = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(alternative);
    CHECK(alternative.on_stage[kOwner] == 1 && !node(alternative,3) &&
              miwen_drain_bonus(alternative.seerRobot[kOwner].elfPets[0]) == 0 && cursor(alternative) == cursor(root),
          "real switch erases original stage-bound crit node and 837 bonus without consuming RNG");
    const int ordinary = strike(*sibling,false);
    const Exact other(alternative);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const int actual = strike(*fork,i<2);
        const int baseline = strike(empty,false);
        CHECK(actual == (i<2 ? 2*baseline : baseline) && cursor(replay) == cursor(empty.context()),
              "actual real two-turn critical window doubles same-variance red then naturally expires");
        if (i == 0) CHECK_EQ(actual,2*ordinary,"same hit variance gives ordinary red in the separately switched branch");
        before.matches(direct.context(),"cloned critical hit cannot advance native independent play");
        CHECK_EQ(actual,strike(direct,i<2),"genuine copied critical strike and expiry match separate native game");
        Exact(direct.context()).matches(replay,"actual HP, levels, raw timers, RNG, tape and typed storage match");
        parked.matches(root,"copied critical turns cannot advance the original legal decision");
        other.matches(alternative,"actual switched branch is isolated from continuing crit and expiry");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
