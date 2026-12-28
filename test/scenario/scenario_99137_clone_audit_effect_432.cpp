// Effect 432: the unmodified DB carrier 21883 [432:2] zeros the foe's hit
// multiplier immediately and on the following ROUND_START for a first mover.
// 10004/10013 have native 100% accuracy, but aren't must-hit. Native must-hit
// 10037 still lands; switching the protected owner invalidates the ON_STAGE node.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kCast = 21883, kEffect = 432, kRounds = 2;
constexpr int kPhysical = 10004, kSpecial = 10013, kSure = 10037;
constexpr int kPhysicalSlot = 0, kSpecialSlot = 1, kSureSlot = 2;
constexpr int kHp = 3000;
constexpr unsigned kSeed = 1234u;
constexpr State kTiming = State::BATTLE_ROUND_START;
constexpr auto kKey = (std::uint64_t{kEffect} << 32) | kEffect;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit caster", {kCast, kSure, kSure, kSure, kSure}, 200, 100, kHp);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kSure, kSure, kSure, kSure, kSure}, 150, 100, kHp);
    const auto foe = scenario::make_pet(3, "audit opponent", {kPhysical, kSpecial, kSure, kPhysical, kSpecial}, 100, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* tick(const BattleContext& ctx) {
    const auto& nodes = ctx.skills_effects.at(kTiming, kOwner);
    const auto it = nodes.find(kKey);
    return it == nodes.end() ? nullptr : &it->second;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* node = tick(ctx);
    CHECK(node, "432 live ROUND_START miss node survives clone materialization");
    CHECK_EQ(ctx.skills_effects.at(kTiming, kOwner).size(), 1u, "exactly one protected owner's ROUND_START node");
    CHECK_EQ(ctx.skills_effects.active_round_count(kOwner), 1, "exactly one active owner window");
    CHECK_EQ(ctx.skills_effects.active_round_count(kFoe), 0, "432 is not registered on the attacker");
    CHECK(node->owner() == kOwner && node->getTriggerState() == kTiming && node->source_id_ == kEffect &&
              node->getRegisteredRound() == start && node->getDurationRounds() == kRounds &&
              node->valid_id_ == ctx.round_effect_valid_id[kOwner] && !node->isExpired(ctx.roundCount) &&
              node->isRoundEffect() && !node->isActionOneShot() && node->scope_ == EffectScope::ON_STAGE && !node->once_,
          "432 retained the actual first-mover window, owner, scope, and epoch");
    const auto& e = *node->getEffect();
    CHECK((e.id == kEffect && e.left_round == kRounds && e.logic == fn && EffectFactory::is_clone_audited(e) &&
              !e.args.extra && e.args.owned_int_args == std::vector{kOwner, kFoe} &&
              e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{2}),
          "432's audited registered function dispatches the genuine tick from its owned side pair");
}

bool live_window(const BattleContext& ctx) {
    const auto* node = tick(ctx);
    return node && !node->isExpired(ctx.roundCount) && node->valid_id_ == ctx.round_effect_valid_id[kOwner];
}

int actor_events(const BattleContext& ctx, std::size_t begin, EventType type, int side, int skill = 0) {
    return count_events(ctx, begin, [&](const BattleEvent& e) {
        return e.type == type && e.actor == side && e.target == 1 - side && (!skill || e.skill_id == skill);
    });
}

void attack(auto& duel, int slot, Action owner_action, bool suppressed, bool hit) {
    const auto& ctx = duel.context();
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const int owner_slot = owner_action == Action::ChoosePet ? 1 : ctx.on_stage[kOwner];
    const int hp = ctx.seerRobot[kOwner].elfPets[owner_slot].hp();
    const auto& move = pet(ctx, kFoe).skills[slot];
    const int pp = move.pp;
    const int cast_pp = pet(ctx, kOwner).skills[0].pp;
    submit(duel, kOwner, owner_action, owner_action == Action::ChoosePet ? 1 : 0);
    submit(duel, kFoe, Action::SelectSkill, slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the FSM resolved exactly one real round");
    CHECK_EQ(ctx.on_stage[kOwner], owner_slot, "the attack targeted the expected active owner or reserve");
    CHECK_EQ(ctx.ws.hit_rate_mod[kOwner], 1.0f, "432 only suppresses the opponent's accuracy");
    CHECK_EQ(ctx.ws.hit_rate_mod[kFoe], suppressed ? 0.0f : 1.0f, "432 suppresses accuracy only in the original timing window");
    CHECK(ctx.ws.skill_resolution_ready[kFoe] &&
              ctx.ws.skill_exec_result[kFoe] == (hit ? SkillExecResult::HIT : SkillExecResult::SKILL_INVALID),
          "the attempted attack actually resolved at the hit gate");
    CHECK_EQ(move.pp, pp - 1, "a real opposing attempt spent one PP, even on a miss");
    CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_SKILL_USED, kFoe, move.id), 1, "one real opposing move use");
    CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_HIT, kFoe), hit ? 1 : 0, "one opposing hit only if it landed");
    CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_SKILL_INVALID, kFoe), hit ? 0 : 1, "the miss used the actual invalid-skill path");
    const int loss = hp - pet(ctx, kOwner).hp();
    CHECK_EQ(loss > 0, hit, "only landed probing attacks reduced HP");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE) return false;
        CHECK(e.actor == kFoe && e.target == kOwner && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                  e.amount == loss, "ordinary red tape damage exactly matches the owner's HP loss");
        return true;
    }), hit ? 1 : 0, "exactly one red damage event on a hit, none on a miss");
    if (owner_action == Action::SelectSkill) {
        CHECK_EQ(pet(ctx, kOwner).skills[0].pp, cast_pp - 1, "the real carrier spent one PP");
        CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_SKILL_USED, kOwner, kCast), 1, "one real 21883 use");
        CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_HIT, kOwner), 1, "the true cast landed before the foe's miss");
        CHECK(ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT && !ctx.is_second_mover(kOwner),
              "the genuine 21883 cast had first-mover HIT timing");
    }
}

EffectFn prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& e = check_native(move, kEffect, {kRounds});
    CHECK(move.id == kCast && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 100 &&
              move.must_hit && move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty() &&
              move.effectBranches().size() == 1 && e.left_round == 0 && e.args.owned_vec_offsets.empty() &&
              move.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "the complete DB carrier retains its sole original HIT clause, not the runtime tick tag");
    constexpr std::array ids{kPhysical, kSpecial, kSure};
    for (int slot = 0; slot < static_cast<int>(ids.size()); ++slot) {
        const auto& s = pet(ctx, kFoe).skills[slot];
        CHECK(s.id == ids[slot] && s.type == (slot == kSpecialSlot ? SkillType::Special : SkillType::Physical) &&
                  s.accuracy == 100 && s.must_hit == (slot == kSureSlot) && s.power == (slot == kSureSlot ? 60 : 40) &&
                  s.critical_strike_rate == 0.0f && s.priority == 0 && s.effectBranches().empty() && s.carryEffects.empty(),
              "each opposing probe retains native properties; no edited accuracy, outcomes, or side effects");
    }
    CHECK(!live_window(ctx), "no 432 node before the real cast");
    attack(source, kPhysicalSlot, Action::Skip, false, true);
    const int start = ctx.roundCount;
    attack(source, kPhysicalSlot, Action::SelectSkill, true, false);
    check_window(ctx, start, e.logic);
    return e.logic;
}

void test_window() {
    const auto robots = fixture();
    Source mother(robots, kSeed), direct(robots, kSeed);
    const auto fn = prepare(mother);
    CHECK(prepare(direct) == fn, "independent same-seed play cast the same audited native effect");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "no-clone control reached the same decision inside the window");
    const auto display_key = std::to_string(static_cast<int>(kTiming)) + "_p" + std::to_string(kOwner);
    const auto& display = parked.state.at("skillEffects").at(display_key).at("effects");
    CHECK_EQ(std::ranges::count_if(display, [&](const auto& e) {
        return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("registeredRound") == start &&
               e.at("duration") == kRounds && e.at("isExpired") == false && e.at("invalidated") == false;
    }), 1, "fullstate displays exactly one live 432 window");

    // MUT: skip skills_effects only around this materialization. Admission and
    // fresh_decision must succeed; the first specific assertion is the 432 node.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the cloned window and decision match the source");

    auto sibling = mother.clone();
    const auto& sure = sibling->context();
    check_window(sure, start, fn);
    attack(*sibling, kSureSlot, Action::Skip, true, true);
    CHECK(!live_window(sure), "must-hit bypassed accuracy without extending the original window");
    const Checkpoint sure_parked(sure);
    parked.matches(root, "the bypass did not alter the source");
    parked.matches(replay, "the bypass did not alter the replay");

    auto switched = mother.clone();
    const auto& reserve = switched->context();
    attack(*switched, kSpecialSlot, Action::ChoosePet, false, true);
    CHECK(!live_window(reserve) && reserve.round_effect_valid_id[kOwner] != root.round_effect_valid_id[kOwner] &&
              reserve.seerRobot[kOwner].elfPets[0].hp() == pet(root, kOwner).hp(),
          "only the switched branch invalidates the owner's window and takes a hit on the reserve");
    const Checkpoint switch_parked(reserve);
    parked.matches(root, "switching did not invalidate the source");
    parked.matches(replay, "switching did not invalidate the replay");

    for (bool inside : {true, false}) {
        const Checkpoint before_direct(direct.context());
        attack(*fork, kSpecialSlot, Action::Skip, inside, !inside);
        before_direct.matches(direct.context(), "replay cannot advance independent direct play");
        parked.matches(root, "replay cannot advance the original window");
        sure_parked.matches(sure, "replay cannot advance the must-hit sibling");
        switch_parked.matches(reserve, "replay cannot advance the switched sibling");
        attack(direct, kSpecialSlot, Action::Skip, inside, !inside);
        Checkpoint(direct.context()).matches(replay, "same seed and actual FSM inputs match HP, PP, RNG, buckets and tape");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "real RNG draw counts match");
        CHECK(!live_window(replay), "432 expired at the first decision after the last protected action");
    }
    CHECK(!tick(replay) && replay.skills_effects.active_round_count(kOwner) == 0, "expired tick was cleaned up and counted out");
    check_window(root, start, fn);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
