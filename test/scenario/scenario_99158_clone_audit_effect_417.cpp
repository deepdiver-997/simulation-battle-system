// Effect 417: full DB move 30812 [585:1,1,1,1,1,1; 417:3,100; 843:2,1].
// The original cast includes red damage; the paired on-stage AFTER_ACTION nodes
// heal from the acting owner's raw red ledger in the cast round and the next two.
#include "clone_audit_harness.h"

#include <optional>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kHp = 4500;
constexpr int kEffect = 417, kRounds = 3, kPct = 100;
constexpr int kMove = 30812, kBasic = 10037, kAttribute = 20017, kCounter = 16308;
constexpr int kCastSlot = 0, kBasicSlot = 1, kAttributeSlot = 2, kFastSlot = 3;
constexpr int kCounterSlot = 0, kSkip = -1;
constexpr unsigned kSeed = 1234u;
constexpr auto kFirst = State::BATTLE_FIRST_AFTER_ACTION;
constexpr auto kSecond = State::BATTLE_SECOND_AFTER_ACTION;
constexpr auto kPriority = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "audit caster", {kMove, kBasic, kAttribute, kCounter, kBasic}, 200, 220, kHp);
    const auto foe = scenario::make_pet(3, "audit foe", {kCounter, kBasic, kBasic, kBasic, kBasic}, 100, 1800, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

EffectFn check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 130 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty(),
          "the whole original non-sure-hit special attack retains its DB move rules");
    const auto& branches = move.effectBranches();
    CHECK(branches.size() == 1 && branches.contains(SkillExecResult::HIT), "only the original HIT branch is present");
    const auto& hit = branches.at(SkillExecResult::HIT);
    CHECK_EQ(hit.size(), 3u, "the full carrier preserves 585, 417 and 843 in order");
    const auto clause = [&](int i, int id, std::initializer_list<int> slice) {
        const auto& e = hit[i].effect;
        const auto& ints = e.args.owned_int_args;
        CHECK(e.id == id && hit[i].registerState == State::BATTLE_FIRST_SKILL_EFFECT && e.left_round == 0 &&
                  e.logic == EffectFactory::getInstance().getEffect(id).logic && EffectFactory::is_clone_audited(e) &&
                  !Skills::is_parsed_unit_effect(e) && !e.args.extra && e.args.vec_count == 0 &&
                  ints.size() == slice.size() + 2 && std::equal(slice.begin(), slice.end(), ints.begin() + 2),
              "unchanged native DB payload and cast timing for clause " << id);
        return e.logic;
    };
    clause(0, 585, {1, 1, 1, 1, 1, 1});
    const auto own = clause(1, kEffect, {kRounds, kPct});
    clause(2, 843, {2, 1});
    return own;
}

const ContinuousEffect* live_node(const BattleContext& ctx, State timing, int id) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() != id || node.isExpired(ctx.roundCount) ||
            node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!found, "at most one live node per timing for each carrier clause");
        found = &node;
    }
    return found;
}

void check_window(const BattleContext& ctx, int cast_round, EffectFn original_logic) {
    for (State timing : {kFirst, kSecond}) {
        const auto* node = live_node(ctx, timing, kEffect);
        // MUT(skills_effects): fail here, before any generic checkpoint comparison.
        CHECK(node, "417 clone retained both live AFTER_ACTION nodes in skills_effects");
        CHECK(node->getTriggerState() == timing && node->owner() == kOwner && node->source_id_ == kEffect &&
                  node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->isRoundEffect() &&
                  node->getRegisteredRound() == cast_round && node->getDurationRounds() == kRounds,
              "417 retains the original caster scope, source, timing and inclusive cast-round lifetime");
        const auto& tick = *node->getEffect();
        const auto& args = tick.args;
        CHECK((tick.logic == original_logic && EffectFactory::is_clone_audited(tick) && !args.extra &&
               args.owned_int_args == std::vector{kOwner, kFoe, kPct} && args.owned_vec_offsets == std::vector{0} &&
               args.owned_vec_sizes == std::vector{3}), "417 tick uses the registered function with its tagged owned payload");
    }
}

void check_display(const Checkpoint& cp) {
    const auto& buckets = cp.state.at("skillEffects");
    for (State timing : {kFirst, kSecond}) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
        const auto& entries = buckets.at(key).at("effects");
        CHECK_EQ(std::ranges::count_if(entries, [](const auto& e) {
            return e.at("effectId") == kEffect && e.at("sourceId") == kEffect &&
                   e.at("isExpired") == false && e.at("invalidated") == false;
        }), 1, "fullstate exposes one live 417 entry for each original timing");
    }
}

void check_absent(const BattleContext& ctx) {
    CHECK(!live_node(ctx, kFirst, kEffect) && !live_node(ctx, kSecond, kEffect), "neither 417 bucket remains live at expiry");
}

void round(auto& game, int owner_slot, int foe_slot, std::optional<State> heal_at = std::nullopt) {
    const auto& ctx = game.context();
    const auto& owner = active(ctx, kOwner);
    const auto& foe = active(ctx, kFoe);
    const auto from = ctx.tape_.samples().size();
    const int start = ctx.roundCount, owner_hp = owner.hp(), foe_hp = foe.hp();
    const int owner_pp = owner_slot == kSkip ? 0 : owner.skills[owner_slot].pp;
    const int foe_pp = foe_slot == kSkip ? 0 : foe.skills[foe_slot].pp;
    const bool owner_red = owner_slot != kSkip && owner_slot != kAttributeSlot;
    const bool foe_red = foe_slot != kSkip;
    auto rng = ctx.rng();
    if (owner_slot == kCastSlot) {
        rng.next(); // The foe's first action is a real must-hit red attack.
        CHECK(rng.next() % 100 < 95, "a natural accuracy word hits the unchanged 95% carrier");
        rng.next(); // The carrier then consumes its own red variance word.
    } else {
        if (owner_red) rng.next();
        if (foe_red) rng.next();
    }
    submit(game, kOwner, owner_slot == kSkip ? Action::Skip : Action::SelectSkill, std::max(0, owner_slot));
    submit(game, kFoe, foe_slot == kSkip ? Action::Skip : Action::SelectSkill, std::max(0, foe_slot));
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, start + 1, "the selected operations completed one real FSM round");
    const auto check_use = [&](int side, const ElfPet& pet, int slot, int pp) {
        CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
            return e.type == EventType::EVENT_SKILL_USED && e.actor == side && slot != kSkip &&
                   e.skill_id == pet.skills[slot].id && e.used_attribute == (side == kOwner && slot == kAttributeSlot);
        }), slot == kSkip ? 0 : 1, "the genuine selected skill executed exactly once, or the side skipped");
        if (slot != kSkip) {
            CHECK(ctx.ws.skill_exec_result[side] == SkillExecResult::HIT, "the actual selected skill hit");
            CHECK_EQ(pet.skills[slot].pp, pp - 1, "the real selected skill paid its own PP");
        }
    };
    check_use(kOwner, owner, owner_slot, owner_pp);
    check_use(kFoe, foe, foe_slot, foe_pp);
    const int dealt = ctx.ws.raw_attack_damage[kOwner], received = ctx.ws.raw_attack_damage[kFoe];
    CHECK(owner_red ? dealt > 0 : dealt == 0, "only a real owner red attack populates its damage ledger");
    CHECK(foe_red ? received > 0 : received == 0, "only a real foe red attack populates its damage ledger");
    CHECK_EQ(foe.hp(), foe_hp - dealt, "real red damage landed on the foe without another damage source");
    const int gain = heal_at ? dealt * kPct / 100 : 0;
    if (heal_at) CHECK(owner_red && gain > 0 && owner_hp + gain < kHp, "the heal amount is positive and not capped");
    CHECK_EQ(owner.hp(), owner_hp - received + gain, "owner HP accounts separately for the real incoming red damage and 417 heal");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_HEAL_RESTORED || e.target != kOwner) return false;
        CHECK(heal_at && e.actor == -1 && e.state == static_cast<int>(*heal_at) && e.amount == gain,
              "only the acting owner's correct AFTER_ACTION restores the exact raw-red share once; got actor="
              << e.actor << " state=" << e.state << " amount=" << e.amount << "; expected state="
              << (heal_at ? static_cast<int>(*heal_at) : -1) << " amount=" << gain
              << "; priority owner=" << ctx.ws.preemptive_level[kOwner] << " foe=" << ctx.ws.preemptive_level[kFoe]);
        return true;
    }), heal_at ? 1 : 0, "a live red action heals once; attribute, skip and expired red never heal");
    CHECK(ctx.rng().state() == rng.state() && ctx.rng().draw_count() == rng.draw_count(),
          "only the natural cast accuracy and real red variance consume RNG words");
}

EffectFn prepare(Source& game) {
    const auto& ctx = game.context();
    const auto& owner = active(ctx, kOwner);
    const auto& counter = active(ctx, kFoe).skills[kCounterSlot];
    CHECK(counter.id == kCounter && counter.must_hit && counter.priority == 2 && counter.effectBranches().empty(),
          "the real priority counter comes from its unchanged DB move");
    check_native(owner.skills[kAttributeSlot], 4, {kSpeed, 100, 2});
    const auto logic = check_carrier(owner.skills[kCastSlot]);
    round(game, kSkip, kCounterSlot); // Actual damage opens enough HP headroom; do not inject battle state.
    const int start = ctx.roundCount;
    round(game, kCastSlot, kCounterSlot, kSecond);
    for (int stage : ctx.ability_levels[kOwner]) CHECK_EQ(stage, 1, "585 genuinely raised each caster stage");
    CHECK_EQ(ctx.ws.preemptive_level[kOwner], 0, "843 does not apply in its casting round");
    const auto* priority = live_node(ctx, kPriority, 843);
    CHECK(priority && priority->getRegisteredRound() == start + 1 && priority->getDurationRounds() == 2,
          "the unchanged 843 sibling still registers its separate next-two-round priority boost");
    check_window(ctx, start, logic);
    return logic;
}

void test_lifesteal() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    const auto logic = prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent same-seed play reached the exact armed decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, logic);
    check_display(Checkpoint(replay));
    parked.matches(replay, "the clone reproduced all three original clauses and the actual cast");

    auto sibling = mother.clone();
    const auto& alternate = sibling->context();
    round(*sibling, kSkip, kCounterSlot); // A live skip does not heal even when the opponent lands a red hit.
    check_window(alternate, start, logic);
    round(*sibling, kFastSlot, kCounterSlot, kFirst); // Real first action uses the other copied timed node.
    check_absent(alternate);
    parked.matches(root, "the alternative skip and attack did not advance the source");
    parked.matches(replay, "the alternate continuation did not touch the main replay");
    const Checkpoint sibling_parked(alternate);

    const auto both = [&](int owner_slot, int foe_slot, std::optional<State> heal_at = std::nullopt) {
        const Checkpoint before(direct.context());
        round(*fork, owner_slot, foe_slot, heal_at);
        before.matches(direct.context(), "the clone cannot advance the independent FSM");
        round(direct, owner_slot, foe_slot, heal_at);
        Checkpoint(direct.context()).matches(replay, "same-seed direct continuation agrees on HP, PP, stages, RNG, buckets and tape");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "exact direct and cloned draw histories agree");
        parked.matches(root, "continuing the clone does not advance the parked mother");
        sibling_parked.matches(alternate, "continuing the clone does not touch the alternate branch");
    };
    both(kBasicSlot, kCounterSlot, kSecond); // Real +2 counter beats the original +1 companion.
    CHECK_EQ(replay.ws.preemptive_level[kOwner], 1, "843 grants its authentic +1 while 417 heals as the second mover");
    check_window(replay, start, logic);
    both(kAttributeSlot, kSkip);
    CHECK_EQ(replay.ability_levels[kOwner][kSpeed], 3, "the real attribute effect landed, but it did not trigger lifesteal");
    CHECK_EQ(replay.ws.preemptive_level[kOwner], 1, "the original 843 companion also worked in its second round");
    CHECK_EQ(replay.roundCount, start + kRounds, "the cast round counts toward the three-round window");
    check_absent(replay);
    both(kBasicSlot, kSkip);
    CHECK_EQ(replay.ws.preemptive_level[kOwner], 0, "843 expires naturally too");
    CHECK_EQ(active(replay, kOwner).skills[kCastSlot].pp, 9, "no later round recast 30812");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_lifesteal();
}
