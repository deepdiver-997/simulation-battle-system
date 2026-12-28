// Effect 32: real 10723 [32:5] adds 6.25 percentage points of critical
// chance immediately and through a five-round window. Probe a real landed
// critical on a following attack with zero intrinsic critical rate.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 10723;
constexpr int kBasic = 10037;
constexpr int kRounds = 5;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_node(const BattleContext& ctx) {
    for (const auto& [key, n] : ctx.skills_effects.at(State::BATTLE_ROUND_START, kOwner)) {
        (void)key;
        if (n.getEffectId() == 32 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* n = live_node(ctx);
    CHECK(n, "32 clone materialized the live critical-rate modifier in skills_effects");
    CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == kRounds && n->source_id_ == 32 &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_, "the original on-stage window and timing were preserved");
    const auto& e = *n->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{2}), "the original sides in the persistent tick are self-contained and audited");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 32, {kRounds}).logic;
    CHECK(move.id == kMove && move.accuracy == 100 && !move.must_hit && move.critical_strike_rate == 0.0f &&
              pet(ctx, kOwner).skills[1].critical_strike_rate == 0.0f, "the carrier and ordinary follow-up have zero native crit in this fixture");
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    const int start = ctx.roundCount;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && pet(ctx, kFoe).hp() < hp, "the original cast hit and consumed use normally");
    CHECK(ctx.ws.crit_rate_add[kOwner] == 6.25f, "the original real cast wrote its immediate 6.25-point addition");
    check_window(ctx, start, fn);
    return fn;
}

bool test_crit(unsigned seed) {
    Source mother(fixture(), seed);
    Source direct(fixture(), seed);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "both real battles created the exact audited cast identity");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the original additive chance window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the branch retained its eligible crit addition and RNG cursor");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_node(other), "the switched reserve did not inherit the on-stage modifier");
    parked.matches(root, "the sibling's switch did not remove the mother's chance window");
    parked.matches(replay, "the sibling's switch did not remove the other fork's window");
    const Checkpoint switched(other);

    bool saw_critical = false;
    for (int i = 1; i <= kRounds; ++i) {
        const bool live = i < kRounds;
        const int hp = pet(replay, kFoe).hp();
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, 1);
        submit(*fork, kFoe, Action::Skip);
        fresh_decision(replay);
        before.matches(direct.context(), "replay did not advance direct play's RNG or HP");
        parked.matches(root, "the source kept its original cursor and untouched future window");
        switched.matches(other, "the alternate owner stayed parked in its own branch");
        submit(direct, kOwner, Action::SelectSkill, 1);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "the actual crit rolls, hits, HP, PP, buckets and tape agree");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "draw count agrees with direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
        CHECK_EQ(hp - pet(replay, kFoe).hp(), replay.resolvedDamage.final, "actual red damage matches its settled snapshot");
        CHECK(pet(replay, kFoe).hp() < hp && replay.ws.crit_rate_add[kOwner] == (live ? 6.25f : 0.0f),
              "true attacks used the original add on each live round and zero after expiry");
        if (live) saw_critical = saw_critical || replay.resolvedDamage.isCrit;
        else CHECK(!replay.resolvedDamage.isCrit, "zero inherent chance cannot crit after the copied modifier expires");
    }
    CHECK(!live_node(replay), "the old timed modifier is inactive after its original window");
    return saw_critical;
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    bool critical = false;
    for (unsigned seed : {1234u, 42u, 9u, 21u, 61u, 100u, 456u, 9'021u}) {
        critical = test_crit(seed);
        if (critical) break;
    }
    CHECK(critical, "one genuine post-clone critical hit occurred with no inherent critical rate");
}
