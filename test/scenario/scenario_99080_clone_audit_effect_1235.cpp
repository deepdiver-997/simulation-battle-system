// Effect 1235: real 37351 [1235:2,50,2] rolls immediately and at the
// remaining ROUND_START tick. Success writes dodge; the fallback zeroes
// two distinct random opposing PP slots through the existing primitive.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 37351;
constexpr int kBasic = 10037;
constexpr int kProbe = 10009; // 100 accuracy, not sure-hit; can actually be dodged.

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kProbe, kProbe, kProbe, kProbe, kProbe}, 100, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    for (const auto& [key, n] : ctx.skills_effects.at(State::BATTLE_ROUND_START, kOwner)) {
        (void)key;
        if (n.getEffectId() == 1235 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* tick = live_tick(ctx);
    CHECK(tick, "1235 clone materialized the live RNG and PP window in skills_effects");
    CHECK(tick->getRegisteredRound() == start && tick->getDurationRounds() == 2 && tick->source_id_ == 1235 &&
              tick->scope_ == EffectScope::ON_STAGE && !tick->once_, "duration, source, and scope are unchanged");
    const auto& e = *tick->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, 2, 50, 2} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5}),
          "the dynamic RNG tick keeps the exact original five-integer payload");
}

using Pp = std::array<int, 5>;
Pp pp(const BattleContext& ctx) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = pet(ctx, kFoe).skills[i].pp;
    return result;
}

int usable_slot(const BattleContext& ctx) {
    const auto counts = pp(ctx);
    for (std::size_t i = 0; i < counts.size(); ++i) if (counts[i] > 1) return static_cast<int>(i);
    CHECK(false, "at most four of five real PP slots could be zeroed");
    return -1;
}

int check_fallback(const BattleContext& ctx, std::size_t from, const Pp& before, State timing) {
    const auto after = pp(ctx);
    std::array<bool, 5> seen{};
    const int n = count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_PP_REDUCED || e.target != kFoe) return false;
        CHECK(e.state == static_cast<int>(timing) && e.slot >= 0 && e.slot < 5 && !seen[e.slot],
              "the fallback writes distinct actual PP slots at the original timing");
        CHECK(e.amount == before[e.slot] && after[e.slot] == 0, "each expected PP event reconciles a formerly positive slot");
        seen[e.slot] = true;
        return true;
    });
    for (std::size_t i = 0; i < seen.size(); ++i) {
        CHECK(seen[i] == (before[i] > 0 && after[i] == 0), "no unreported PP zeroing occurred");
    }
    return n;
}

EffectFn prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 1235, {2, 50, 2}).logic;
    CHECK(move.id == kMove && move.accuracy == 95 && !move.must_hit, "use the real unmodified DB carrier");
    CHECK(!pet(ctx, kFoe).skills[0].must_hit && pet(ctx, kFoe).skills[0].accuracy == 100, "ordinary true dodge probe is not sure-hit");
    const int start = ctx.roundCount;
    const int own_pp = move.pp;
    const auto before = pp(ctx);
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, own_pp - 1, "the real carrier spent a PP");
    const bool dodge = ctx.ws.dodge_rate[kOwner] == 1.0f;
    CHECK_EQ(check_fallback(ctx, from, before, State::BATTLE_FIRST_SKILL_EFFECT), dodge ? 0 : 2,
             "the initial roll either sets dodge or zeroes two positive slots");
    check_window(ctx, start, fn);
    return fn;
}

struct Outcome { bool dodge; int zeroed; };
Outcome test_window(unsigned seed) {
    Source mother(fixture(), seed);
    Source direct(fixture(), seed);
    const auto fn = prepare(mother);
    CHECK(prepare(direct) == fn, "matching seed and fixture produced the same audited node");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same-seed direct play reached the same live chance window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the fork retained the exact RNG cursor, PP slots and continuing tick");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live_tick(other), "the switched sibling does not carry the live node");
    parked.matches(root, "the sibling did not advance the source's RNG or PP");
    parked.matches(replay, "the sibling did not advance replay's RNG or PP");
    const Checkpoint sibling_parked(other);
    const auto both = [&](int slot) {
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, Action::SelectSkill, slot);
        fresh_decision(replay);
        before.matches(direct.context(), "fork rolls did not advance direct play's cursor or PP");
        parked.matches(root, "the original cursor, PP and live payload remained parked");
        sibling_parked.matches(other, "the switched sibling kept its own state");
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, Action::SelectSkill, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed real rolls match PP, HP, cursors, timers, buckets and events");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "random draw counts agree too");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };

    const int slot = usable_slot(replay);
    const auto before = pp(replay);
    const auto from = replay.tape_.samples().size();
    const int hp = pet(replay, kOwner).hp();
    both(slot);
    const bool dodged = replay.ws.dodge_rate[kOwner] == 1.0f;
    const int count = check_fallback(replay, from, before, State::BATTLE_ROUND_START);
    if (dodged) {
        CHECK(count == 0 && pet(replay, kFoe).skills[slot].pp == before[slot] - 1 && pet(replay, kOwner).hp() == hp,
              "real use paid PP but the 100-accuracy attack missed under the copied dodge tick");
    } else {
        CHECK(count <= 2, "the fallback can hit at most two distinct slots, including slots already depleted");
    }
    CHECK(!live_tick(replay), "the exclusive end leaves no live probability window");
    const int after = pet(replay, kOwner).hp();
    const auto later = replay.tape_.samples().size();
    const auto later_pp = pp(replay);
    both(usable_slot(replay));
    CHECK_EQ(check_fallback(replay, later, later_pp, State::BATTLE_ROUND_START), 0, "the expired window cannot zero more PP");
    CHECK(replay.ws.dodge_rate[kOwner] == 0.0f && pet(replay, kOwner).hp() < after,
          "the ordinary attack lands after dodge and the window have cleared");
    return {dodged, count};
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    bool dodged = false;
    bool zeroed_two = false;
    for (unsigned seed : {1234u, 42u, 9u, 21u, 61u, 100u}) {
        const auto result = test_window(seed);
        dodged = dodged || result.dodge;
        zeroed_two = zeroed_two || result.zeroed == 2;
        if (dodged && zeroed_two) break;
    }
    CHECK(dodged && zeroed_two, "the deterministic live replays covered both true dodge and two real PP zeroes");
}
