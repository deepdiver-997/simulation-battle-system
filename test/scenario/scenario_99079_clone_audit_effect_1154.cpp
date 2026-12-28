// Effect 1154: real 31745 [1154:3,250,0] installs an InRounds
// end-of-round fixed hit on skill use, doubled only when HP is lower.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 31745;
constexpr int kHeal = 20309;
constexpr int kBasic = 10037;
constexpr int kHp = 3000;
constexpr int kAmount = 250;
constexpr int kRounds = 3;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kHeal, kBasic, kBasic, kBasic}, 200, 100, kHp);
    owner.hp() -= 900;
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 150, 100, kHp);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    for (const auto& [key, entry] : ctx.skills_effects.at(State::BATTLE_ROUND_END, kOwner)) {
        (void)key;
        if (entry.getEffectId() == 1154 && entry.isRoundEffect() && !entry.isExpired(ctx.roundCount) &&
            entry.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &entry;
    }
    return nullptr;
}

void check_tick(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* tick = live_tick(ctx);
    CHECK(tick, "1154 clone materialized the original live round-end fixed-damage node");
    CHECK(tick->source_id_ == 1154 && tick->scope_ == EffectScope::ON_STAGE && !tick->once_ &&
              tick->getDurationRounds() == kRounds && tick->getRegisteredRound() == start,
          "the original unexpired window retains its duration, origin and on-stage lifetime");
    const auto& e = *tick->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kRounds, kAmount} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{4}),
          "exact original timed arguments use the audited cast identity and an owned tagged slice");
}

void check_damage(const BattleContext& ctx, std::size_t from, int foe_hp, int expected, bool red_hit) {
    int red = 0, fixed = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
            else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::FIXED) && e.amount == expected &&
                          e.state == static_cast<int>(State::BATTLE_ROUND_END) && (red > 0) == red_hit,
                      "the exact fixed segment is applied at ROUND_END after any red attack");
                ++fixed;
            }
        }
    }
    CHECK_EQ(fixed, expected > 0 ? 1 : 0, "only a qualifying in-window use produces the fixed segment");
    CHECK_EQ(red > 0, red_hit, "only attack rounds produce ordinary red damage");
    CHECK_EQ(pet(ctx, kFoe).hp(), foe_hp - red - expected, "authoritative HP reconciles red and window damage");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 1154, {kRounds, kAmount, 0}).logic;
    CHECK(move.id == kMove && move.accuracy == 90 && !move.must_hit && move.type == SkillType::Physical,
          "the full actual DB move retains its hit behavior and original effective argument slice");
    check_native(pet(ctx, kOwner).skills[1], 43, {3});
    const int start = ctx.roundCount;
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the original real carrier paid PP");
    check_damage(ctx, from, hp, 2 * kAmount, true);
    CHECK(pet(ctx, kOwner).hp() < pet(ctx, kFoe).hp(), "the true lower-HP cast round exercised the doubling rule");
    check_tick(ctx, start, fn);
    return fn;
}

void test_fixed_window() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "both real battles created the same audited node");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same-seed direct play reached the fixed damage window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_tick(replay, start, fn);
    parked.matches(replay, "the exact original persistent fixed-damage node reached the branch");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_tick(other), "only the alternate owner's switch cleared its window");
    parked.matches(root, "switching in another branch did not clear the mother");
    parked.matches(replay, "switching in another branch did not clear replay");
    const Checkpoint sibling_parked(other);
    const auto both = [&](Action action, int slot, int fixed, bool red) {
        const int hp = pet(replay, kFoe).hp();
        const auto from = replay.tape_.samples().size();
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, action, slot);
        submit(*fork, kFoe, Action::Skip);
        fresh_decision(replay);
        control.matches(direct.context(), "branch inputs do not advance direct play");
        parked.matches(root, "the original lower-HP decision stayed parked");
        sibling_parked.matches(other, "the switched branch stayed independent");
        submit(direct, kOwner, action, slot);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "same-seed inputs give the same exact HP, PP, RNG, timers, buckets and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        check_damage(replay, from, hp, fixed, red);
    };
    both(Action::SelectSkill, 1, kAmount, false);
    CHECK_EQ(pet(replay, kOwner).hp(), kHp, "the genuine attribute heal is included in the round-end HP comparison");
    check_tick(replay, start, fn);
    both(Action::Skip, 0, 0, false);
    CHECK(replay.roundCount == start + kRounds && !live_tick(replay), "the window is inactive at its exact exclusive end");
    both(Action::SelectSkill, 2, 0, true);
    CHECK(!live_tick(replay), "ordinary damage after expiry no longer produces a fixed hit");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_fixed_window();
}
