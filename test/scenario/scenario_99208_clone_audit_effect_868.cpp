// Real 19150 [868:2] clears a real Accuracy boost and lowers the target's
// actual priority only for the next round. Full 25587 supplies a genuine +2
// window so 10031 probes +4 versus +2 around this fixture's retained +3.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 19150, kBuff = 20065, kBasic = 10037, kQuick = 10031, kHaste = 25587;
constexpr unsigned kSeed = 1234u;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kMove,kBasic,kBasic,kBasic,kBasic}, 120, 150, 5500);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kMove,kBasic,kBasic,kBasic,kBasic}, 120, 150, 5500);
    const auto foe = scenario::make_pet(3, "audit enemy", {kBuff,kQuick,kHaste,kBasic,kBasic}, 220, 150, 5500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}), SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void turn(auto& game, Action a, int own_slot, Action b, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game, kOwner, a, own_slot);
    submit(game, kFoe, b, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "actual legal choices advance one FSM round");
}

const ContinuousEffect* node(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(kTiming, kOwner);
    const auto it = std::find_if(bucket.begin(), bucket.end(), [](const auto& p) { return p.second.source_id_ == 868; });
    return it == bucket.end() ? nullptr : &it->second;
}

void live(const BattleContext& ctx, int start) {
    const auto* n = node(ctx);
    CHECK(n && n->getRegisteredRound() == start && n->getDurationRounds() == 1 && n->owner() == kOwner &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_ && n->isRoundEffect() && n->getTriggerState() == kTiming &&
              n->valid_id_ == ctx.round_effect_valid_id[kOwner] && !n->isExpired(ctx.roundCount),
          "genuine 868 NextRounds runtime node preserves owner, epoch, lifetime and timing");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx, kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
    CHECK((e.logic == cast.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector{kFoe,0,2} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
          "exact original three integers remain separate from the real untagged cast");
}

void prepare(Source& game, bool buffed) {
    const auto& ctx = game.context();
    const auto& cast = pet(ctx, kOwner).skills[0];
    check_native(cast, 868, {2});
    const auto& buff = pet(ctx, kFoe).skills[0];
    check_native(buff, 4, {5,100,1});
    CHECK(!node(ctx) && cast.id == kMove && cast.type == SkillType::Special && cast.power == 85 && cast.accuracy == 100 &&
              !cast.must_hit && cast.priority == 3 && cast.maxPP == 20 && cast.critical_strike_rate == 0.0f &&
              cast.carryEffects.empty() && buff.id == kBuff && buff.must_hit, "full actual 19150 and 20065 preserve native gates and PP");
    const int buff_pp = buff.pp;
    const auto rng = ctx.rng().state();
    turn(game, Action::Skip, 0, buffed ? Action::SelectSkill : Action::Skip);
    CHECK(ctx.ability_levels[kFoe][5] == int(buffed) && buff.pp == buff_pp - int(buffed) && ctx.rng().state() == rng,
          "real Attribute creates only the genuine Accuracy boost without shifting the random cursor");
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    const auto& haste = pet(ctx, kFoe).skills[2];
    const int haste_pp = haste.pp;
    CHECK(haste.id == kHaste && haste.must_hit && haste.effectBranches().at(SkillExecResult::HIT).size() == 3,
          "the opposing real 25587 keeps all original clauses, including its next-round +2");
    const int hp = pet(ctx, kFoe).hp(), pp = cast.pp;
    turn(game, Action::SelectSkill, 0, Action::SelectSkill, 2);
    CHECK(cast.pp == pp - 1 && haste.pp == haste_pp - 1 && pet(ctx, kFoe).hp() < hp && ctx.rng().draw_count() == draws + 2 &&
              ctx.ability_levels[kFoe][5] == 0, "the naturally landed +3 selection clears genuine Accuracy, and both original skills spend PP");
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.amount == 1;
    }), int(buffed), "genuine clear event distinguishes an actual boost from no successful clear");
    if (buffed) live(ctx, ctx.roundCount);
    else CHECK(!node(ctx), "a real hit without boosts does not create the window");
}

struct Duel { int own_damage, foe_damage; bool operator==(const Duel&) const = default; };

Duel duel(auto& game, bool penalty) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[1];
    const auto& foe = pet(ctx,kFoe).skills[1];
    CHECK(own.id == kBasic && foe.id == kQuick && own.priority == 0 && foe.priority == 2 && own.must_hit &&
              !foe.must_hit && foe.accuracy == 100 && foe.effectBranches().empty(),
          "the real unchanged damage probes retain original priority zero and plus two, and original hit flags");
    const int own_hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp(), own_pp = own.pp, foe_pp = foe.pp;
    const auto draws = ctx.rng().draw_count();
    turn(game, Action::SelectSkill, 1, Action::SelectSkill, 1);
    const Duel hit{own_hp - pet(ctx,kOwner).hp(), foe_hp - pet(ctx,kFoe).hp()};
    const int foe_right = ctx.ws.preemptive_level[kFoe];
    std::cout << "868: round=" << ctx.roundCount - 1 << " priority=" << ctx.ws.preemptive_level[kOwner] << ':' << foe_right
              << " foe_second=" << ctx.is_second_mover(kFoe) << " red=" << hit.own_damage << ':' << hit.foe_damage << std::endl;
    CHECK_EQ(foe_right, penalty ? 2 : 4, "868 cloned timed penalty reduces the real foe haste from +4 to +2");
    CHECK(ctx.is_second_mover(kFoe) == penalty && hit.own_damage > 0 && hit.foe_damage > 0 &&
              own.pp == own_pp - 1 && foe.pp == foe_pp - 1 && ctx.rng().draw_count() == draws + 3,
          "effective priority decides actual mover order with both genuine red hits and PP spends");
    return hit;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::uint64_t draws;
    explicit Exact(const BattleContext& ctx) : base(ctx), timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {}
    void matches(const BattleContext& ctx, const char* reason) const {
        base.matches(ctx, reason);
        CHECK(timers == ctx.abnormal_status_end_round && draws == ctx.rng().draw_count(), reason << ": actual timers and draws");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), no_boost(fixture(),kSeed);
    prepare(mother,true);
    prepare(direct,true);
    prepare(no_boost,false);
    duel(no_boost,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "independent actual clear produces the same live original decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    live(replay, root.roundCount);
    parked.matches(replay, "the copied runtime priority node is not a selection node");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling, Action::ChoosePet, 1, Action::Skip);
    CHECK(other.on_stage[kOwner] == 1 && other.round_effect_valid_id[kOwner] != root.round_effect_valid_id[kOwner],
          "the actual different input changes owner roster slot and epoch");
    duel(*sibling,false);
    const Exact switched(other);
    parked.matches(root, "the actual switch cannot change the original decision");
    parked.matches(replay, "the actual switch cannot change replay's live node");
    for (bool penalty : {true,false}) {
        const Exact before(direct.context());
        const auto replayed = duel(*fork,penalty);
        before.matches(direct.context(), "the replay probe cannot advance the independent game");
        CHECK(replayed == duel(direct,penalty), "real outcomes match independently through expiry");
        Exact(direct.context()).matches(replay, "exact priority continuation with HP, PP, stages, timers, buckets, RNG and tape");
        parked.matches(root, "paired continuation cannot affect source window");
        switched.matches(other, "paired continuation cannot affect genuine alternate team slot");
    }
    CHECK(!node(replay), "ordinary cleanup removes the expired runtime node after the next round");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
