// Effect 54: real 15087 [54:2,2] halves opposing red damage with the
// original current-round start on first use in order and next-round start when slower.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 15087, kBasic = 10037, kRounds = 2;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture(bool first) {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, first ? 200 : 50, 100, 4000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 180, 4000);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_node(const BattleContext& ctx) {
    for (const auto& [key, n] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (n.getEffectId() == 54 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* n = live_node(ctx);
    CHECK(n, "54 clone materialized the original live fractional-reduction node");
    CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == kRounds && n->source_id_ == 54 &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_, "the original two-round start, scope and source remain unchanged");
    const auto& e = *n->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, 50} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{3}), "the original 50-percent tick payload is self-owned with the audited identity");
}

void check_hit(const BattleContext& ctx, int hp, bool mitigated) {
    const int base = ctx.ws.guard_detect_damage[kOwner];
    CHECK(base > 1 && ctx.ws.guard_detect_happened[kOwner], "the actual opposing red hit has a measurable no-reduction view");
    CHECK_EQ(hp - pet(ctx, kOwner).hp(), mitigated ? base / 2 : base, "the true red hit uses exactly the original integer half only in its active round");
}

void play(auto& battle, bool cast, bool mitigated) {
    const auto& ctx = battle.context();
    const int hp = pet(ctx, kOwner).hp();
    const int foe_hp = pet(ctx, kFoe).hp();
    const int pp = pet(ctx, kOwner).skills[0].pp;
    submit(battle, kOwner, cast ? Action::SelectSkill : Action::Skip);
    submit(battle, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    if (cast) CHECK(pet(ctx, kFoe).hp() < foe_hp && pet(ctx, kOwner).skills[0].pp == pp - 1,
                    "the authentic attack actually landed and spent one PP");
    check_hit(ctx, hp, mitigated);
}

EffectFn prepare(Source& battle, bool first) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 54, {kRounds, 2}).logic;
    CHECK(move.id == kMove && move.type == SkillType::Special && move.accuracy == 95 && !move.must_hit && move.priority == 0,
          "use the complete real 15087 attack with all its original hit rules");
    const int cast_round = ctx.roundCount;
    play(battle, true, first);
    CHECK(ctx.is_second_mover(kOwner) != first && ctx.ws.damage_reduce_mul[kOwner][0] == 50,
          "the actual cast still writes one immediate 50-percent slot, before or after the incoming attack depending on order");
    check_window(ctx, first ? cast_round : ctx.roundCount, fn);
    return fn;
}

void test_fraction() {
    Source fast(fixture(true), 1234u);
    prepare(fast, true);
    play(fast, false, true);
    play(fast, false, false);
    Source mother(fixture(false), 1234u);
    Source direct(fixture(false), 1234u);
    const auto fn = prepare(mother, false);
    CHECK(prepare(direct, false) == fn, "independent true second-mover cast left the same registered identity");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both real late casts reached the original live fractional window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the branch copied original state and live timed reduction");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int reserve_hp = other.seerRobot[kOwner].elfPets[1].hp();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::SelectSkill);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_node(other), "only the alternate branch invalidated the caster's original window");
    check_hit(other, reserve_hp, false);
    parked.matches(root, "switching could not invalidate the original reduction node");
    parked.matches(replay, "the alternate hit did not advance replay's window");
    const Checkpoint switched(other);

    const std::array<std::pair<bool, bool>, 6> cases{{{false, true}, {false, true}, {false, false},
                                                       {true, false}, {false, true}, {false, true}}};
    int expected_start = start;
    for (const auto [cast, mitigated] : cases) {
        const Checkpoint control(direct.context());
        play(*fork, cast, mitigated);
        control.matches(direct.context(), "the replay could not advance its independent control");
        parked.matches(root, "the original timed node did not expire or refresh with replay");
        switched.matches(other, "the switched recipient stayed independent");
        if (cast) expected_start = replay.roundCount;
        if (replay.roundCount < expected_start + kRounds) check_window(replay, expected_start, fn);
        else CHECK(!live_node(replay), "the two actual half-damage rounds are followed by expiry");
        play(direct, cast, mitigated);
        Checkpoint(direct.context()).matches(replay, "true reduced red damage, HP, PP, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_fraction();
}
