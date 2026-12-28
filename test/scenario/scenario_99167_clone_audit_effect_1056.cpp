// Effect 1056: complete DB move 31034 [1056:2,101:100]. A real drop
// reverses before the seal is issued; the original damage-derived heal stays active.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 31034, kAttack = 10037, kGrowl = 20002, kAgility = 20017;
constexpr int kPhysicalAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 100, 3500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kAttack, kGrowl, kAgility, kAttack, kAttack}, 100, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const RuleTicket* seal(const BattleContext& ctx) {
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id == 1056) return &ticket;
    }
    return nullptr;
}

void live_seal(const BattleContext& ctx) {
    const auto* ticket = seal(ctx);
    CHECK(ticket, "1056 clone materialized the original reversal-conditional seal ticket");
    CHECK(ticket->category == RuleCategory::SEAL && ticket->subtype == static_cast<int>(SealKind::SEAL_ATTRIBUTE) &&
              ticket->source_owner == kOwner && ticket->target == kFoe && ticket->scope == EffectScope::ON_STAGE &&
              ticket->remaining_counts == 0 && ticket->remaining_rounds == 1 && !ticket->condition,
          "the actual two-round seal entered its final round with no per-attempt predicate");
}

void prepare(Source& source, bool dropped) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 95 &&
              move.must_hit && move.priority == 0 && move.pp == 5 && move.maxPP == 5 && move.carryEffects.empty(),
          "31034 is the unmodified full carrier");
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.effectBranches().size() == 1 && hit.size() == 2 && move.carryEffects.empty(),
          "both native clauses remain assembled without a selection or carry effect");
    CHECK(hit[0].effect.id == 1056 && EffectFactory::is_clone_audited(hit[0].effect) &&
              !hit[0].effect.args.extra && hit[0].effect.args.owned_int_args == std::vector({kOwner, kFoe, 2}),
          "the full 1056 clause keeps the original two-round duration");
    CHECK(hit[1].effect.id == 101 && hit[1].registerState == State::BATTLE_FIRST_AFTER_ACTION &&
              EffectFactory::is_clone_audited(hit[1].effect) && !hit[1].effect.args.extra &&
              hit[1].effect.args.owned_int_args == std::vector({kOwner, kFoe, 100}),
          "the original 101 co-clause is the full damage-derived heal");
    check_native(pet(ctx, kFoe).skills[1], 5, {kPhysicalAttack, 100, -1});
    check_native(pet(ctx, kFoe).skills[2], 4, {kSpeed, 100, 2});
    const int full_hp = pet(ctx, kOwner).hp();
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill, 0);
    fresh_decision(ctx);
    CHECK(pet(ctx, kOwner).hp() < full_hp, "the authentic opposing red hit creates missing HP for the co-clause");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, dropped ? Action::SelectSkill : Action::Skip, dropped ? 1 : 0);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kPhysicalAttack], dropped ? -1 : 0,
             "only the real 20002 drop supplies grounds for reversal");
    const int hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == 4 && pet(ctx, kFoe).hp() < foe_hp, "31034 actually landed and paid a finite PP");
    CHECK_EQ(ctx.ability_levels[kOwner][kPhysicalAttack], dropped ? 1 : 0, "only the real drop was reversed");
    const int gained = pet(ctx, kOwner).hp() - hp;
    CHECK_EQ(gained, std::min(full_hp - hp, foe_hp - pet(ctx, kFoe).hp()), "retained 101 restores the damage-derived HP up to the missing amount");
    CHECK(gained > 0, "the genuine heal co-clause changed HP");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == gained;
    }), 1, "the original heal co-clause actually emits its restoration");
    if (dropped) live_seal(ctx);
    else CHECK(!seal(ctx), "a true hit without a reversed decline did not grant a seal");
}

void attribute(auto& game, bool blocked) {
    const auto& ctx = game.context();
    const int speed = ctx.ability_levels[kFoe][kSpeed], pp = pet(ctx, kFoe).skills[2].pp;
    const auto from = ctx.tape_.samples().size();
    submit(game, kOwner, Action::Skip);
    submit(game, kFoe, Action::SelectSkill, 2);
    fresh_decision(ctx);
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kOwner && e.target == kFoe &&
               e.amount == 1056 && e.blocked && e.grant_id > 0;
    }), int(blocked), "the real attribute skill is blocked only by the living 1056 ticket");
    CHECK_EQ(ctx.ability_levels[kFoe][kSpeed], speed + (blocked ? 0 : 2), "the actual speed boost follows the seal outcome");
    CHECK_EQ(pet(ctx, kFoe).skills[2].pp, pp - 1, "each real attempted action paid PP");
    CHECK(!seal(ctx), "the real seal expires after its remaining round");
}

void test_seal() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), without_drop(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    prepare(without_drop, false);
    attribute(without_drop, false);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent real reversal and healing produced the same live decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    live_seal(replay);
    parked.matches(replay, "clone preserved the actual reversal, damage, heal and live seal");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int hp = pet(other, kOwner).hp(), pp = pet(other, kFoe).skills[3].pp;
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill, 3);
    fresh_decision(other);
    CHECK(pet(other, kOwner).hp() < hp && pet(other, kFoe).skills[3].pp == pp - 1 && !seal(other),
          "a real attack is not blocked by an attribute-only seal");
    parked.matches(root, "the attack branch did not advance the original seal");
    parked.matches(replay, "the attack branch did not advance the replay seal");
    const Checkpoint attacked(other);
    for (bool blocked : {true, false}) {
        const Checkpoint prior(direct.context());
        attribute(*fork, blocked);
        prior.matches(direct.context(), "continuing the replay does not advance independent direct play");
        parked.matches(root, "blocking or expiring the replay seal did not affect the original");
        attacked.matches(other, "the attack branch stayed independent from the attribute branch");
        attribute(direct, blocked);
        Checkpoint(direct.context()).matches(replay, "HP, PP, stages, buckets, RNG, inputs and tape match actual direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_seal();
}
