// Effect 924: real 35849 [924:2,3] arms delayed max-HP drain only
// for subsequently executed attacking skills, not its own cast or an attribute use.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 35849;
constexpr int kBasic = 10037;
constexpr int kAgility = 20017;
constexpr int kMax = 3300;
constexpr int kDrain = kMax / 3;
constexpr std::array<State, 2> kTimings{State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION};

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kAgility, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() = 950;
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_node(const BattleContext& ctx, State timing) {
    for (const auto& [key, n] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (n.getEffectId() == 924 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int armed, EffectFn fn) {
    for (auto timing : kTimings) {
        const auto* n = live_node(ctx, timing);
        CHECK(n, "924 clone materialized both live next-round attack-drain nodes");
        CHECK(n->getRegisteredRound() == armed + 1 && n->getDurationRounds() == 2 && n->source_id_ == 924 &&
                  n->scope_ == EffectScope::ON_STAGE && !n->once_, "both original next-round windows retain their own metadata");
        const auto& e = *n->getEffect();
        CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, 2, 3, armed} &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5}),
              "both original side/divisor and arm-round payloads are owned and audited");
    }
}

struct Probe {
    int hp;
    int foe_hp;
    std::size_t from;
    Probe(const BattleContext& ctx, int target)
        : hp(pet(ctx, kOwner).hp()), foe_hp(ctx.seerRobot[kFoe].elfPets[target].hp()), from(ctx.tape_.samples().size()) {}
};

void check_result(const BattleContext& ctx, const Probe& before, bool attacks, bool drains) {
    fresh_decision(ctx);
    int red = 0, pink = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
            else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::FIXED) && e.amount == kDrain && red > 0 &&
                          (e.state == static_cast<int>(kTimings[0]) || e.state == static_cast<int>(kTimings[1])),
                      "the true max-HP drain occurred after an actual red attack, at the right timing");
                ++pink;
            }
        }
    }
    CHECK_EQ(red > 0, attacks, "only genuinely executed attacking choices land ordinary red damage in the fixture");
    CHECK_EQ(pink, drains ? 1 : 0, "only an in-window attacking choice triggers one original drain");
    CHECK_EQ(pet(ctx, kFoe).hp(), before.foe_hp - red - pink * kDrain, "real foe HP reconciles exact fixed and red damage");
    CHECK_EQ(pet(ctx, kOwner).hp(), before.hp + pink * kDrain, "original nominal restoration matches the true one-third hit");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 924, {2, 3}).logic;
    CHECK(move.id == kMove && move.type == SkillType::Special && move.accuracy == 95 && !move.must_hit,
          "the real DB carrier retains all of its original attack properties");
    const int pp = move.pp;
    const int armed = ctx.roundCount;
    const Probe before(ctx, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_result(ctx, before, true, false);
    CHECK_EQ(move.pp, pp - 1, "the authentic armed attack spent one PP");
    check_window(ctx, armed, fn);
    return fn;
}

void test_attack_drain() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "direct play reached the same actual armed window");
    const auto& root = mother.context();
    const int armed = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same nondefault next-round drain decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, armed, fn);
    parked.matches(replay, "the copied dual attack-drain nodes retain their real state");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Probe other_before(other, 1);
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    check_result(other, other_before, true, true);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == pet(root, kFoe).hp(),
          "only the actual new target took the sibling's attack and drain");
    parked.matches(root, "the alternate attack did not update the original HP or timer");
    parked.matches(replay, "the alternate attack did not advance replay's window");
    const Checkpoint switched(other);
    for (const auto [slot, attack, drain] : std::array<std::array<int, 3>, 3>{{{2, 0, 0}, {1, 1, 1}, {1, 1, 0}}}) {
        const Probe before(replay, 0);
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, slot);
        submit(*fork, kFoe, Action::Skip);
        check_result(replay, before, attack != 0, drain != 0);
        control.matches(direct.context(), "the replay does not advance direct play");
        parked.matches(root, "the original arm-round and pre-drain HP remain parked");
        switched.matches(other, "the sibling's distinct target stayed independent");
        submit(direct, kOwner, Action::SelectSkill, slot);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "real drain, stages, HP, PP, statuses, RNG and buckets match direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_attack_drain();
}
