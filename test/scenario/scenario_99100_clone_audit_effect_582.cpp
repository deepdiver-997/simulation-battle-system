// Effect 582: real 17081 [582:2] runs the existing post-red survival
// bridge, then grants two next-round critical attacks only if the foe lives.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 17081;
constexpr int kBasic = 10037;

std::array<SeerRobot, 2> fixture(bool lethal = false) {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 110, 2800);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 2800);
    auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 2800);
    if (lethal) foe.hp() = 1;
    const auto foe_reserve = scenario::make_pet(4, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 2800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, foe_reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    for (const auto& [key, node] : ctx.skills_effects.at(State::BATTLE_ROUND_START, kOwner)) {
        (void)key;
        if (node.getEffectId() == 582 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
            node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* node = live_tick(ctx);
    CHECK(node, "582 clone materialized the live nonlethal critical window in skills_effects");
    CHECK(node->getRegisteredRound() == start && node->getDurationRounds() == 2 && node->source_id_ == 582 &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_, "the post-hit bridge kept its original next-round metadata");
    const auto& e = *node->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{2}), "the live crit tick now carries the same audited identity with an exact side slice");
    for (auto timing : {State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION}) {
        for (const auto& [key, n] : ctx.skills_effects.at(timing, kOwner)) {
            (void)key;
            if (n.getEffectId() != 582) continue;
            const auto& bridge = *n.getEffect();
            CHECK(n.isExpired(ctx.roundCount) && bridge.logic == fn &&
                      bridge.args.owned_int_args == std::vector<int>({kOwner, kFoe, 2}),
                  "any physically retained cast bridge is already expired and has distinct owned payload");
        }
    }
}

EffectFn cast(Source& source, bool lethal) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 582, {2}).logic;
    CHECK(move.id == kMove && move.accuracy == 95 && !move.must_hit && move.type == SkillType::Special,
          "the full original DB damage is unmodified");
    CHECK_EQ(pet(ctx, kOwner).skills[1].critical_strike_rate, 0, "the ordinary follow-up has zero natural critical chance");
    const int start = ctx.roundCount + 1;
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    const int remaining = ctx.seerRobot[kFoe].elfPets[0].hp();
    CHECK(move.pp == pp - 1 && remaining < hp, "the real cast hit and used a PP");
    CHECK(!ctx.crit_happened[kOwner], "the cast itself is not granted the next-round critical flag");
    if (lethal) CHECK(remaining == 0 && !live_tick(ctx), "the actual lethal cast created no next-round window");
    else {
        fresh_decision(ctx);
        CHECK(remaining > 0, "the nonlethal hit target genuinely survived");
        check_window(ctx, start, fn);
    }
    return fn;
}

void test_window() {
    Source lethal(fixture(true), 1234u);
    cast(lethal, true);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother, false);
    CHECK(cast(direct, false) == fn, "direct play reached the original live post-hit critical window");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same seed reaches the real nonlethal fork decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the actual window survived materialization");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_tick(other), "the alternate switch clears only its own modifier");
    parked.matches(root, "the switch did not alter the mother's window");
    parked.matches(replay, "the switch did not alter the continuing fork");
    const Checkpoint switched(other);
    for (bool crit : {true, true, false}) {
        const int hp = pet(replay, kFoe).hp();
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, 1);
        submit(*fork, kFoe, Action::Skip);
        fresh_decision(replay);
        before.matches(direct.context(), "the fork did not advance direct play");
        parked.matches(root, "the parked mother did not acquire the fork's real crit or expiry results");
        switched.matches(other, "the switched branch remained independent");
        submit(direct, kOwner, Action::SelectSkill, 1);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "actual attacks, flags, damage, PP, RNG and tape match direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK(replay.ws.must_crit[kOwner] == crit && replay.resolvedDamage.isCrit == crit && pet(replay, kFoe).hp() < hp,
              "the genuine ordinary attack is critical only in the original two next rounds");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
