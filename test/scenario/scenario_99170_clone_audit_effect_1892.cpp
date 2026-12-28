// 1892: full original 28587 [885,191,1892,619,81]. The real cast must
// drain BEFORE we park; the two owner-scoped AFTER_ACTION nodes must survive
// the clone alongside every coeffect. No setup outside real FSM input.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 28587, kWeak = 10001, kPrep = 10037, kFast = 10630;
constexpr int kEffect = 1892, kDuration = 4, kDrain = 300, kDenom = 2, kFallback = 200;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION;
constexpr State kSecond = State::BATTLE_SECOND_AFTER_ACTION;
constexpr State kMoveRight = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr auto kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit owner", {kMove, kWeak, kWeak, kWeak, kWeak}, 200, 100, 6000);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kWeak, kWeak, kWeak, kWeak, kWeak}, 180, 100, 6000);
    const auto foe = scenario::make_pet(3, "audit foe", {kPrep, kFast, kPrep, kPrep, kPrep}, 100, 4500, 9000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* active(const BattleContext& ctx, State timing, int source) {
    const auto& bucket = ctx.skills_effects.at(timing, kOwner);
    const auto key = (static_cast<std::uint64_t>(source) << 32) | static_cast<std::uint64_t>(source);
    const auto found = bucket.find(key);
    if (found == bucket.end() || found->second.isExpired(ctx.roundCount) ||
        found->second.valid_id_ != ctx.round_effect_valid_id[kOwner]) return nullptr;
    return &found->second;
}

void check_windows(const BattleContext& ctx, int start) {
    const auto fn = pet(ctx, kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).at(2).effect.logic;
    for (const State timing : {kFirst, kSecond}) {
        const auto* n = active(ctx, timing, kEffect);
        CHECK(n && n->getTriggerState() == timing && n->owner() == kOwner && n->source_id_ == kEffect &&
              n->getRegisteredRound() == start && n->getDurationRounds() == kDuration && n->isRoundEffect() &&
              n->valid_id_ == ctx.round_effect_valid_id[kOwner] && n->scope_ == EffectScope::ON_STAGE && !n->once_,
              "both actual 1892 nodes retain their original owner, lifetime, source, stage epoch and repeatability");
        const auto& e = *n->getEffect();
        CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && e.left_round == kDuration && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, kDrain, kDenom, kFallback} &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5} &&
               e.args.int_args == e.args.owned_int_args.data() && e.args.vec_offsets == e.args.owned_vec_offsets.data() &&
               e.args.vec_sizes == e.args.owned_vec_sizes.data()), "native dispatch owns precisely the original five-int tick payload");
    }
}

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 95 &&
          move.must_hit && move.priority == 0 && move.maxPP == 5 && move.pp == 5 && hit.size() == 5 &&
          move.effectBranches().size() == 1 && move.selection_effects().size() == 1 && move.carryEffects.empty(),
          "real complete 28587, without forcing hit, pruning effects, or replacing the body");
    const std::array ids{885, 191, kEffect, 619, 81};
    const std::array payloads{std::vector{0,1,1}, std::vector{0,1,4}, std::vector{0,1,4,300,2,200},
                              std::vector{0,1,2,2}, std::vector{0,1,2}};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == payloads[i] && e.args.vec_count == 0 && !e.args.extra &&
              !Skills::is_parsed_unit_effect(e) && EffectFactory::is_clone_audited(e), "retain native DB clause " << ids[i]);
    }
    const auto& priority = move.selection_effects().front();
    CHECK((priority.registerState == kMoveRight && Skills::is_base_priority_effect(priority.effect) &&
           priority.effect.args.owned_int_args == std::vector{kOwner, kFoe, 0}), "retain assembled base-priority effect");
}

void check_applied_coeffects(const BattleContext& ctx, int cast_round) {
    for (const int level : ctx.ability_levels[kOwner]) CHECK_EQ(level, 1, "885 applied the genuine undoubled stage boost");
    for (int id : {619, 81}) {
        const auto* n = active(ctx, kMoveRight, id);
        CHECK(n && n->getRegisteredRound() == cast_round + 1 && n->getDurationRounds() == 2 && !n->once_ &&
              n->scope_ == EffectScope::ON_STAGE && EffectFactory::is_clone_audited(*n->getEffect()),
              "retained live original next-round coeffect " << id);
    }
    const auto& tickets = ctx.rule_center_.entries();
    const auto ward = [&](RuleCategory category) {
        return std::ranges::any_of(tickets, [&](const auto& t) {
            return t.source_owner == kOwner && t.target == kOwner && t.source_effect_id == 191 && t.category == category &&
                   !ctx.rule_center_.is_expired(t, ctx.roundCount) &&
                   (category != RuleCategory::IMMUNE ||
                    (t.subtype == static_cast<int>(ImmunityType::ANOMALY) && t.tier == static_cast<int>(ImmunityTier::Modern)));
        });
    };
    CHECK(ward(RuleCategory::IMMUNE) && ward(RuleCategory::REFLECT), "both live 191 immunity and reflection tickets were genuinely granted");
}

void same(const Checkpoint& checkpoint, const BattleContext& want, const BattleContext& got, const char* label) {
    checkpoint.matches(got, label);
    CHECK(got.abnormal_status_end_round == want.abnormal_status_end_round, label << ": raw anomaly timers");
    for (int side = 0; side < 2; ++side) {
        CHECK(std::equal(std::begin(want.ability_levels[side]), std::end(want.ability_levels[side]),
                         std::begin(got.ability_levels[side])), label << ": raw stages");
    }
}

void turn(auto& game, Action op, int owner_slot, Action fp, int foe_slot = 0) {
    const int round = game.context().roundCount;
    submit(game, kOwner, op, owner_slot);
    submit(game, kFoe, fp, foe_slot);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "the real input advanced exactly one round");
}

const StateSample& timing_sample(const BattleContext& ctx, std::size_t from, int round, State timing) {
    const auto& samples = ctx.tape_.samples();
    const auto it = std::find_if(samples.begin() + from, samples.end(), [&](const auto& s) {
        return s.state == static_cast<int>(timing) && s.round == round;
    });
    CHECK(it != samples.end(), "real tape contains timing " << static_cast<int>(timing));
    return *it;
}

bool fixed_drain(const BattleEvent& e) {
    return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
           e.damage_kind == static_cast<int>(DamageKind::FIXED);
}

bool heal(const BattleEvent& e) { return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner; }

bool fallback(const BattleEvent& e) {
    return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
           e.damage_kind == static_cast<int>(DamageKind::TRUE_DMG);
}

void no_tick(const BattleContext& ctx, std::size_t from) {
    CHECK_EQ(count_events(ctx, from, [](const auto& e) { return fixed_drain(e) || heal(e) || fallback(e); }), 0,
             "no fixed drain, matching heal, or compensation on nonuse, switched owner, or expiry");
}

void use(auto& game, int slot, bool second, int amount, bool use_fast = false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[slot];
    const auto& fast = pet(ctx, kFoe).skills[1];
    const int pp = move.pp, foe_pp = fast.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    turn(game, Action::SelectSkill, slot, use_fast ? Action::SelectSkill : Action::Skip, 1);
    CHECK(move.pp == pp - 1 && fast.pp == foe_pp - int(use_fast), "authentic selected moves paid finite PP");
    CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == move.id;
    }), 1, "the selected authentic owner move actually executed");
    if (amount == 0) {
        no_tick(ctx, from);
        return;
    }
    CHECK(ctx.is_second_mover(kOwner) == second, "real first-move result agrees with the expected 1892 timing");
    const State action = second ? kSecond : kFirst;
    const auto& before = timing_sample(ctx, from, round, second ? State::BATTLE_SECOND_ATTACK_DAMAGE : State::BATTLE_FIRST_ATTACK_DAMAGE);
    const auto& after = timing_sample(ctx, from, round, action);
    CHECK((before.hp[kOwner] * kDenom < before.max_hp[kOwner]) == (amount == 2 * kDrain) &&
          before.max_hp[kOwner] - before.hp[kOwner] >= amount && before.hp[kFoe] > amount,
          "measured pre-tick HP chooses the right drain without clamping: " << before.hp[kOwner] << "/" << before.max_hp[kOwner]);
    CHECK_EQ(count_events(ctx, from, fixed_drain), 1, "1892 produced exactly one fixed drain at the owner's AFTER_ACTION");
    CHECK_EQ(count_events(ctx, from, heal), 1, "one corresponding heal for that one landed drain");
    CHECK_EQ(count_events(ctx, from, fallback), 0, "genuine landed pink damage precludes the true fallback");
    const auto dmg = std::find_if(after.events.begin(), after.events.end(), fixed_drain);
    const auto restore = std::find_if(after.events.begin(), after.events.end(), heal);
    CHECK(dmg != after.events.end() && restore != after.events.end() && dmg < restore &&
          dmg->state == static_cast<int>(action) && restore->state == static_cast<int>(action) &&
          dmg->amount == amount && restore->amount == amount && restore->actor == -1,
          "the genuine fixed hit and heal land in that player's same AFTER_ACTION, in order");
    CHECK(after.seq == before.seq + 1 && after.hp[kOwner] == before.hp[kOwner] + amount &&
          after.hp[kFoe] == before.hp[kFoe] - amount && pet(ctx, kOwner).hp() == after.hp[kOwner] &&
          pet(ctx, kFoe).hp() == after.hp[kFoe], "actual HP reconciles the drain and the heal, separately from any red damage");
    std::cout << "1892: r" << round << (second ? " SECOND" : " FIRST") << " AFTER_ACTION, " << amount
              << " fixed; owner " << before.hp[kOwner] << " -> " << after.hp[kOwner] << "; foe "
              << before.hp[kFoe] << " -> " << after.hp[kFoe] << std::endl;
}

int prepare(Source& game, bool second_cast = false) {
    const auto& ctx = game.context();
    check_carrier(ctx);
    if (!second_cast) {
        const auto& prep = pet(ctx, kFoe).skills[0];
        const int pp = prep.pp;
        turn(game, Action::Skip, 0, Action::SelectSkill);
        CHECK(prep.id == kPrep && prep.pp == pp - 1 && pet(ctx, kOwner).hp() < 6000 - kDrain &&
              pet(ctx, kOwner).hp() > 3000 && pet(ctx, kFoe).hp() == 9000, "authentic red attack opens real healing headroom");
    }
    const int cast = ctx.roundCount;
    use(game, 0, second_cast, kDrain, second_cast);
    check_windows(ctx, cast + int(second_cast));
    check_applied_coeffects(ctx, cast);
    return cast;
}

void check_display(const Checkpoint& checkpoint) {
    for (const State timing : {kFirst, kSecond}) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
        CHECK(std::ranges::any_of(checkpoint.state.at("skillEffects").at(key).at("effects"), [](const auto& row) {
            return row.at("effectId") == kEffect && row.at("sourceId") == kEffect &&
                   row.at("duration") == kDuration && row.at("scope") == 0;
        }), "fullstate exposes each original 1892 timing node");
    }
}

void test_clone() {
    Source mother(fixture(), kSeed), straight(fixture(), kSeed);
    const int start = prepare(mother);
    CHECK_EQ(prepare(straight), start, "independent play observed the same cast and registration round");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    check_display(parked);
    same(parked, root, straight.context(), "same-seed original play reproduced the actual armed decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_windows(replay, start);
    check_applied_coeffects(replay, start);
    same(parked, root, replay, "actual live nodes and all coeffects match, including HP, PP, buckets, RNG and tape");
    std::cout << "1892: both live nodes admitted" << std::endl;

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto from = other.tape_.samples().size();
    turn(*sibling, Action::ChoosePet, 1, Action::Skip);
    no_tick(other, from);
    CHECK(other.on_stage[kOwner] == 1 && other.round_effect_valid_id[kOwner] != root.round_effect_valid_id[kOwner] &&
          !active(other, kFirst, kEffect) && !active(other, kSecond, kEffect), "real owner switch invalidates both old-stage nodes");
    use(*sibling, 0, false, 0);
    const Checkpoint switched(other);
    same(parked, root, replay, "alternate owner switch did not modify replay");
    same(parked, root, straight.context(), "alternate owner switch did not affect independent straight play");

    const auto paired = [&](auto act, const char* description) {
        const Checkpoint before(straight.context());
        act(*fork);
        before.matches(straight.context(), "replay input cannot advance independent straight play");
        act(straight);
        same(Checkpoint(straight.context()), straight.context(), replay, description);
        parked.matches(root, "root is still parked with original live windows");
        switched.matches(other, "the switched sibling is unchanged by both paired games");
    };
    paired([](auto& game) {
        use(game, 1, false, kDrain);
        const auto& ctx = game.context();
        CHECK(!pet(ctx, kOwner).skills[1].must_hit && ctx.ws.must_hit_grant[kOwner] && ctx.ws.preemptive_level[kFoe] == -2,
              "native 81 grants real must-hit to the basic attack and 619 supplies the genuine -2");
    }, "same-seed FIRST_AFTER_ACTION drain");
    paired([&](auto& game) {
        const auto& ctx = game.context();
        const auto from = ctx.tape_.samples().size();
        const int self_hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp(), pp = pet(ctx, kOwner).skills[1].pp;
        turn(game, Action::Skip, 0, Action::Skip);
        no_tick(ctx, from);
        CHECK(pet(ctx, kOwner).hp() == self_hp && pet(ctx, kFoe).hp() == foe_hp && pet(ctx, kOwner).skills[1].pp == pp,
              "genuine nonuse leaves both HP and PP unchanged");
        check_windows(ctx, start);
    }, "same-seed nonuse leaves both windows alive until the last eligible round");
    paired([&](auto& game) {
        CHECK_EQ(game.context().roundCount, start + kDuration - 1, "last eligible round");
        use(game, 1, true, 2 * kDrain, true);
        CHECK(!active(game.context(), kFirst, kEffect) && !active(game.context(), kSecond, kEffect), "both nodes are expired at the next decision");
    }, "same-seed SECOND_AFTER_ACTION doubles drain below half on the last round");
    paired([](auto& game) { use(game, 1, false, 0); }, "same-seed real use past natural expiry has no drain");
}

void test_second_cast() {
    Source mother(fixture(), kSeed), straight(fixture(), kSeed);
    const int cast = prepare(mother, true);
    CHECK_EQ(prepare(straight, true), cast, "same-seed real second cast");
    auto fork = mother.clone();
    check_windows(fork->context(), cast + 1);
    same(Checkpoint(straight.context()), straight.context(), fork->context(),
         "the genuine second-mover cast drained immediately and preserved the helper's shifted start metadata");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
    test_second_cast();
}
