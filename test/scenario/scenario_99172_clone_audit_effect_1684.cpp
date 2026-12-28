// Effect 1684: full real 28755 [1683,1684]/[3,3]. Lock the active
// target's existing decline against both actual clearing and reversal.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 28755, kGrowl = 20002, kClear = 12316, kReverse = 28790, kAttack = 10037;
constexpr int kAtk = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kClearSlot = 0, kReverseSlot = 1;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kGrowl, kAttack, kAttack, kAttack}, 200, 100, 3500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kClear, kReverse, kAttack, kAttack, kAttack}, 100, 100, 3500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kClear, kReverse, kAttack, kAttack, kAttack}, 80, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const RuleTicket* lock(const BattleContext& ctx) {
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id == 1684 && !ctx.rule_center_.is_expired(ticket, ctx.roundCount)) return &ticket;
    }
    return nullptr;
}

int active_lock(const BattleContext& ctx, int cast_round) {
    const auto* t = lock(ctx);
    CHECK(t, "1684 clone materialized the original opposing drop-lock ticket");
    CHECK(t->category == RuleCategory::IMMUNE && t->subtype == static_cast<int>(ImmunityType::STAT_DROP_LOCK) &&
              t->source_owner == kFoe && t->target == kFoe && t->scope == EffectScope::ON_STAGE &&
              t->remaining_rounds == 3 && t->remaining_counts == 0 && t->register_round == cast_round && !t->condition,
          "the live lock remains on the affected pet's side as an original three-round data-only ticket");
    CHECK(ctx.is_immune(kFoe, ImmunityType::STAT_DROP_LOCK, State::BATTLE_FIRST_SKILL_EFFECT) &&
              !ctx.is_immune(kOwner, ImmunityType::STAT_DROP_LOCK, State::BATTLE_FIRST_SKILL_EFFECT),
          "only the actual target's stored decline is locked");
    CHECK(ctx.is_immune(kOwner, ImmunityType::STAT_CLEAR, State::BATTLE_FIRST_SKILL_EFFECT) &&
              !ctx.is_immune(kOwner, ImmunityType::STAT_BOOST, State::BATTLE_FIRST_SKILL_EFFECT),
          "the unchanged 1683 clause retains the original shared-alias STAT_CLEAR behavior");
    return t->source_id;
}

void check_probe(const BattleContext& ctx, std::size_t from, int slot, int hp, int pp, int stage) {
    const auto& move = pet(ctx, kFoe).skills[slot];
    CHECK_EQ(move.pp, pp - 1, "the genuine clear or reversal attempt spent a PP");
    CHECK(ctx.ws.skill_exec_result[kFoe] == SkillExecResult::HIT, "the borrowed real move reached its normal HIT branch");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == move.id;
    }), 1, "the tape recorded the actual attempted clear or reversal");
    if (slot == kClearSlot) CHECK(pet(ctx, kOwner).hp() < hp, "the original clear-drops attack still dealt real red damage");
    else CHECK_EQ(pet(ctx, kOwner).hp(), hp, "the real attribute reversal is not a damaging attack");
    CHECK_EQ(ctx.ability_levels[kFoe][kAtk], stage, "1684_PROBE_STAGE: actual clear or reversal respects only the target's live lock");
}

int prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty(),
          "use the complete authentic 28755 including its genuine hit rules");
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.effectBranches().size() == 1 && hit.size() == 2, "the original 1683 and 1684 clauses remain assembled");
    for (std::size_t i = 0; i < hit.size(); ++i) {
        const auto& effect = hit[i].effect;
        CHECK(effect.id == 1683 + static_cast<int>(i) && EffectFactory::is_clone_audited(effect) &&
                  !effect.args.extra && effect.args.owned_int_args == std::vector({kOwner, kFoe, 3}),
              "both original audited clauses keep their respective three-round payloads");
    }
    check_native(pet(ctx, kOwner).skills[1], 5, {kAtk, 100, -1});
    check_native(pet(ctx, kFoe).skills[kClearSlot], 3, {});
    check_native(pet(ctx, kFoe).skills[kReverseSlot], 1221, {1});
    submit(source, kOwner, Action::SelectSkill, 1);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kAtk], -1, "real Growl applied the decline before locking it");
    const int cast_round = ctx.roundCount, hp = pet(ctx, kOwner).hp(), pp = pet(ctx, kFoe).skills[kClearSlot].pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill, 0);
    submit(source, kFoe, Action::SelectSkill, kClearSlot);
    fresh_decision(ctx);
    CHECK(move.pp == move.maxPP - 1 && ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT &&
              !ctx.is_second_mover(kOwner), "the real lock carrier landed before the attempted clear");
    active_lock(ctx, cast_round);
    check_probe(ctx, from, kClearSlot, hp, pp, -1);
    return cast_round;
}

void probe(auto& source, int slot, int stage) {
    const auto& ctx = source.context();
    const int hp = pet(ctx, kOwner).hp(), pp = pet(ctx, kFoe).skills[slot].pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill, slot);
    fresh_decision(ctx);
    check_probe(ctx, from, slot, hp, pp, stage);
}

void test_lock() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u);
    const int cast_round = prepare(mother), straight_round = prepare(direct);
    CHECK_EQ(straight_round, cast_round, "independent play applied the lock at the same legal timing");
    const auto& root = mother.context();
    const int lock_handle = active_lock(root, cast_round);
    const Checkpoint parked(root);
    parked.matches(direct.context(), "actual blocked clear produced the same live decision in independent play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(active_lock(replay, cast_round), lock_handle, "original timed lock keeps its handle when cloned");
    parked.matches(replay, "clone retains the exact two real coeffects and target decline");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && !lock(other) && other.ability_levels[kFoe][kAtk] == -1,
          "a genuine target switch removes its own lock before an independent decline on the reserve");
    CHECK(other.is_immune(kOwner, ImmunityType::STAT_CLEAR, State::BATTLE_FIRST_SKILL_EFFECT),
          "the target switch leaves the original caster's 1683 clause in place");
    probe(*sibling, kClearSlot, 0);
    const Checkpoint switched(other);
    parked.matches(root, "switch and clear do not affect the original locked target");
    parked.matches(replay, "switch and clear do not affect the independently cloned locked target");
    for (std::size_t i = 0; i < 3; ++i) {
        const int slot = i == 0 ? kClearSlot : kReverseSlot;
        const int stage = i < 2 ? -1 : 1;
        CHECK_EQ(lock(replay) != nullptr, i < 2, "the original duration lasts through exactly the two remaining probes");
        const Checkpoint before(direct.context());
        probe(*fork, slot, stage);
        before.matches(direct.context(), "continuing the replay does not advance independent play");
        parked.matches(root, "the root still owns its active lock and actual decline");
        switched.matches(other, "the unlocked sibling stays unchanged");
        probe(direct, slot, stage);
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, stages, buckets, RNG and tape agree across the lock and its expiry");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly timers agree");
    }
    CHECK(replay.is_immune(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, static_cast<int>(AbnormalStatusId::Burn)),
          "only the genuine successful reversal after expiry grants the authored 1221 co-result");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_lock();
}
