// Effect 81: full 16856 [81:3] grants its owner's attacks sure-hit in the
// next three rounds, not on cast. Full 21883 [432:2] zeros accuracy without
// editing moves or RNG; real physical/special attacks expose the bypass, and
// an attribute probe, an owner switch, and natural expiry expose its limits.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 81, kRounds = 3;
constexpr int kCast = 16856, kPhysical = 10004, kSpecial = 10013, kAttribute = 20004, kCounter = 21883;
constexpr int kCastSlot = 0, kPhysicalSlot = 1, kSpecialSlot = 2, kAttributeSlot = 3;
constexpr unsigned kSeed = 1234u;
constexpr int kHp = 3000;
constexpr auto kTiming = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr auto kKey = (std::uint64_t{kEffect} << 32) | kEffect;

ElfPet fixture_pet(int id, const char* name, const std::array<int, 5>& ids, int speed) {
    numerical_properties base{};
    for (auto stat : {NumericalPropertyIndex::PHYSICAL_ATTACK, NumericalPropertyIndex::SPECIAL_ATTACK,
                      NumericalPropertyIndex::DEFENSE, NumericalPropertyIndex::SPECIAL_DEFENSE}) base[stat] = 100;
    base[NumericalPropertyIndex::SPEED] = speed;
    base[NumericalPropertyIndex::HP] = kHp;
    return ElfPet(id, name, {0, 0}, Gender::NONE, {}, {}, base, kHp, 0, false,
                  {Skills(ids[0]), Skills(ids[1]), Skills(ids[2]), Skills(ids[3]), Skills(ids[4])});
}

std::array<SeerRobot, 2> fixture() {
    const auto owner = fixture_pet(1, "audit caster", {kCast, kPhysical, kSpecial, kAttribute, kPhysical}, 150);
    const auto reserve = fixture_pet(2, "audit reserve", {kPhysical, kPhysical, kSpecial, kAttribute, kPhysical}, 180);
    const auto foe = fixture_pet(3, "audit opponent", {kCounter, kPhysical, kSpecial, kPhysical, kSpecial}, 250);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* tick(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(kTiming, kOwner);
    const auto it = bucket.find(kKey);
    return it == bucket.end() ? nullptr : &it->second;
}

bool live(const BattleContext& ctx) {
    const auto* node = tick(ctx);
    return node && !node->isExpired(ctx.roundCount) && node->valid_id_ == ctx.round_effect_valid_id[kOwner];
}

void check_window(const BattleContext& ctx, int start, EffectFn logic) {
    const auto* node = tick(ctx);
    CHECK(node, "81 next-round MOVE_RIGHT node survives clone materialization");
    CHECK_EQ(ctx.skills_effects.active_round_count(kOwner), 1, "exactly one owner round window");
    CHECK(!ctx.skills_effects.at(kTiming, kFoe).contains(kKey),
          "81 is not registered on the foe's MOVE_RIGHT bucket");
    CHECK(node->owner() == kOwner && node->getTriggerState() == kTiming && node->source_id_ == kEffect &&
              node->getRegisteredRound() == start && node->getDurationRounds() == kRounds && node->isRoundEffect() &&
              !node->isActionOneShot() && node->scope_ == EffectScope::ON_STAGE && !node->once_ && live(ctx),
          "81 preserves the next-round anchor, duration, owner, source, repeat and on-stage epoch");
    const auto& e = *node->getEffect();
    CHECK((e.id == kEffect && e.left_round == kRounds && e.logic == logic && EffectFactory::is_clone_audited(e) &&
              !e.args.extra && e.args.owned_int_args == std::vector{kOwner, kFoe} &&
              e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{2}),
          "81 retains the original owned side pair tagged to dispatch through the audited cast function");
}

int actor_events(const BattleContext& ctx, std::size_t begin, EventType type, int side, int skill = 0) {
    return count_events(ctx, begin, [&](const BattleEvent& e) {
        return e.type == type && e.actor == side && e.target == 1 - side && (!skill || e.skill_id == skill);
    });
}

void check_counter(const BattleContext& ctx, std::size_t begin, int pp) {
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, pp - 1, "the intact 432 carrier spent one PP");
    CHECK(ctx.ws.skill_exec_result[kFoe] == SkillExecResult::HIT, "the genuine 432 resolved as HIT");
    CHECK(ctx.ws.attack_credential[kFoe].must_hit && !ctx.ws.must_hit_grant[kFoe], "432 uses its own native sure-hit credential");
    CHECK_EQ(ctx.ws.hit_rate_mod[kOwner], 0.0f, "432 actually zeroed the owner's accuracy");
    CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_SKILL_USED, kFoe, kCounter), 1, "one actual 21883 cast");
    CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_HIT, kFoe), 1, "the counter's own native hit resolved");
}

void play(auto& duel, int slot, bool counter, bool suppressed, bool granted, bool hit) {
    const auto& ctx = duel.context();
    const auto begin = ctx.tape_.samples().size();
    const int round = ctx.roundCount;
    const auto& move = pet(ctx, kOwner).skills[slot];
    const int pp = move.pp, foe_pp = pet(ctx, kFoe).skills[0].pp, hp = pet(ctx, kFoe).hp();
    submit(duel, kOwner, Action::SelectSkill, slot);
    submit(duel, kFoe, counter ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the real FSM resolved exactly one round");
    CHECK_EQ(ctx.ws.hit_rate_mod[kOwner], suppressed ? 0.0f : 1.0f, "the genuine 432 counter has the expected accuracy multiplier");
    CHECK_EQ(ctx.ws.hit_rate_mod[kFoe], 1.0f, "the counter only suppresses the 81 owner's accuracy");
    if (counter) check_counter(ctx, begin, foe_pp);
    CHECK(!move.must_hit && !ctx.ws.must_hit_grant[kFoe] &&
              ctx.ws.must_hit_grant[kOwner] == granted && ctx.ws.attack_credential[kOwner].must_hit == granted,
          "only in-window attacks receive effect 81's real pre-hit credential, never via edited move accuracy");
    CHECK(ctx.ws.skill_resolution_ready[kOwner] &&
              ctx.ws.skill_exec_result[kOwner] == (hit ? SkillExecResult::HIT : SkillExecResult::SKILL_INVALID),
          "the actual hit gate distinguishes the granted attack from a suppressed ordinary attempt");
    CHECK_EQ(move.pp, pp - 1, "a real owner attempt burned one PP even on a miss");
    CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_SKILL_USED, kOwner, move.id), 1, "one actual owner skill use");
    CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_HIT, kOwner), hit ? 1 : 0, "only a landed owner move emits HIT");
    CHECK_EQ(actor_events(ctx, begin, EventType::EVENT_SKILL_INVALID, kOwner), hit ? 0 : 1, "the actual miss emits SKILL_INVALID");
    const bool damaging = hit && move.type != SkillType::Attribute;
    const int loss = hp - pet(ctx, kFoe).hp();
    CHECK(damaging ? loss > 0 : loss == 0, "only landed attacks changed the foe's HP");
    CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE) return false;
        CHECK(e.actor == kOwner && e.target == kFoe && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                  e.amount == loss, "red tape damage exactly matches actual opposing HP loss");
        return true;
    }), damaging ? 1 : 0, "exactly one normal damage event per landed attack");
}

EffectFn prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& cast = pet(ctx, kOwner).skills[kCastSlot];
    const auto& e = check_native(cast, kEffect, {kRounds});
    CHECK(cast.id == kCast && cast.type == SkillType::Physical && cast.power == 80 && cast.accuracy == 100 &&
              !cast.must_hit && cast.priority == 2 && cast.maxPP == 20 && cast.critical_strike_rate == 6.25f &&
              cast.carryEffects.empty() && cast.effectBranches().size() == 1 && e.left_round == 0 &&
              e.args.owned_vec_offsets.empty() &&
              cast.effectBranches().at(SkillExecResult::HIT).front().registerState == State::BATTLE_FIRST_SKILL_EFFECT,
          "16856 still has its complete native stats and sole untagged HIT clause");
    const auto& counter = pet(ctx, kFoe).skills[0];
    check_native(counter, 432, {2});
    CHECK(counter.id == kCounter && counter.type == SkillType::Attribute && counter.power == 0 &&
              counter.accuracy == 100 && counter.must_hit && counter.priority == 0 && counter.maxPP == 5 &&
              counter.carryEffects.empty() && counter.effectBranches().size() == 1,
          "the accuracy challenge is the intact audited 21883, not a fixture effect or forced RNG");
    for (int slot : {kPhysicalSlot, kSpecialSlot}) {
        for (int stage : {0, 1}) {
            const auto& probe = ctx.seerRobot[kOwner].elfPets[stage].skills[slot];
            CHECK(probe.id == (slot == kPhysicalSlot ? kPhysical : kSpecial) &&
                      probe.type == (slot == kPhysicalSlot ? SkillType::Physical : SkillType::Special) &&
                      probe.power == 40 && probe.accuracy == 100 && !probe.must_hit && probe.priority == 0 &&
                      probe.critical_strike_rate == 6.25f && probe.effectBranches().empty() && probe.carryEffects.empty(),
                  "each measured attack is the original unmodified physical or special move");
        }
    }
    const auto& attribute = pet(ctx, kOwner).skills[kAttributeSlot];
    check_native(attribute, 5, {1, 100, -1});
    CHECK(attribute.id == kAttribute && attribute.type == SkillType::Attribute && attribute.power == 0 &&
              attribute.accuracy == 100 && !attribute.must_hit && attribute.priority == 0 &&
              attribute.carryEffects.empty() && attribute.effectBranches().size() == 1,
          "the attack-only control is a real non-sure-hit attribute move with its original clause");
    CHECK(!tick(ctx), "no 81 node exists before casting");
    const int cast_round = ctx.roundCount;
    // The original +2 cast lands before 432, which seeds natural suppression for R+1/R+2.
    play(source, kCastSlot, true, true, false, true);
    CHECK(!ctx.is_second_mover(kOwner) && ctx.ws.preemptive_level[kOwner] == 2,
          "the real cast resolved on its own printed priority without a cast-round 81 grant");
    check_window(ctx, cast_round + 1, e.logic);
    return e.logic;
}

void test_window() {
    const auto robots = fixture();
    Source mother(robots, kSeed), direct(robots, kSeed);
    const auto logic = prepare(mother);
    CHECK(prepare(direct) == logic, "independent direct play used the same registered 81 function");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent direct play reached the same next-round decision");
    const auto key = std::to_string(static_cast<int>(kTiming)) + "_p" + std::to_string(kOwner);
    const auto& display = parked.state.at("skillEffects").at(key).at("effects");
    CHECK_EQ(std::ranges::count_if(display, [&](const auto& e) {
        return e.at("effectId") == kEffect && e.at("sourceId") == kEffect && e.at("registeredRound") == start &&
               e.at("duration") == kRounds && e.at("isExpired") == false && e.at("invalidated") == false;
    }), 1, "fullstate shows exactly one live original 81 window");

    // MUT: skip only the skills_effects field during this one materialization.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, logic);
    parked.matches(replay, "the real clone retains the window and the original decision");

    auto attribute = mother.clone();
    play(*attribute, kAttributeSlot, false, true, false, false);
    check_window(attribute->context(), start, logic);
    play(*attribute, kPhysicalSlot, false, true, true, true);
    const Checkpoint attr_parked(attribute->context());

    auto switched = mother.clone();
    const auto& other = switched->context();
    submit(*switched, kOwner, Action::ChoosePet, 1);
    submit(*switched, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.roundCount == start + 1 && other.on_stage[kOwner] == 1 &&
              other.round_effect_valid_id[kOwner] != root.round_effect_valid_id[kOwner] &&
              other.round_effect_valid_id[kFoe] == root.round_effect_valid_id[kFoe] && !live(other),
          "only the owner switch invalidated the previous on-stage epoch while the 81 timer would still be live");
    CHECK(other.seerRobot[kOwner].elfPets[0].hp() == pet(root, kOwner).hp() && pet(other, kOwner).hp() == kHp,
          "switching did not damage either pet or move the grant to the reserve");
    play(*switched, kPhysicalSlot, false, true, false, false);
    CHECK(!tick(other) && other.skills_effects.active_round_count(kOwner) == 0,
          "the reserve's miss under 432 did not resurrect the invalidated 81 window");
    const Checkpoint switch_parked(other);
    parked.matches(root, "the attribute and switched alternates leave the source untouched");
    parked.matches(replay, "the alternate branches did not advance the matched replay");

    // The second-mover counter from R ticks at R+1/R+2; the second-mover
    // recast at R+2 covers R+3/R+4. The same special move hits at R+3 but misses at R+4.
    for (int step = 0; step < 5; ++step) {
        const int slot = step < 2 ? kPhysicalSlot : kSpecialSlot;
        const bool grant = step < kRounds;
        const bool counter = step == 1;
        const bool suppressed = step < 4;
        const bool hit = grant || !suppressed;
        CHECK_EQ(replay.roundCount, start + step, "the probes cover the exact active and expired rounds");
        CHECK_EQ(live(replay), grant, "the original interval is exactly R+1 through R+3 inclusive");
        const Checkpoint before_direct(direct.context());
        play(*fork, slot, counter, suppressed, grant, hit);
        before_direct.matches(direct.context(), "the clone cannot advance the independent direct duel");
        parked.matches(root, "the clone cannot advance or expire its source");
        attr_parked.matches(attribute->context(), "the replay did not advance the attribute sibling");
        switch_parked.matches(other, "the replay did not advance the switched sibling");
        play(direct, slot, counter, suppressed, grant, hit);
        Checkpoint(direct.context()).matches(replay, "same real inputs and seed match HP, PP, buckets, state tape and RNG");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "the natural RNG draw counts also match");
        if (step + 1 < kRounds) check_window(replay, start, logic);
        if (step >= kRounds) CHECK(!tick(replay) && replay.skills_effects.active_round_count(kOwner) == 0,
                                  "the expired 81 node was removed and counted out");
    }
    check_window(root, start, logic);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
