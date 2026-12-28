// Effect 1208: real 36562 [1208:1] turns a truly reversed drop into a
// data-only one-use attack seal; a genuine attribute action does not consume it.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 36562, kGrowl = 20002, kAgility = 20017, kBasic = 10037;
constexpr int kAttack = 0, kSpeed = 4;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 3500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kGrowl, kAgility, kBasic, kBasic, kBasic}, 100, 100, 3500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kGrowl, kAgility, kBasic, kBasic, kBasic}, 80, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const RuleTicket* seal(const BattleContext& ctx) {
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id == 1208 && !ctx.rule_center_.is_expired(ticket, ctx.roundCount)) return &ticket;
    }
    return nullptr;
}

void check_seal(const BattleContext& ctx) {
    const auto* ticket = seal(ctx);
    CHECK(ticket, "1208 clone materialized the actual reversal-triggered attack seal");
    CHECK(ticket->category == RuleCategory::SEAL && ticket->subtype == static_cast<int>(SealKind::SEAL_ATTACK) &&
              ticket->source_owner == kOwner && ticket->target == kFoe && ticket->scope == EffectScope::ON_STAGE &&
              ticket->remaining_counts == 1 && !ticket->condition,
          "the original unconsumed ticket is data-only, attack-only and has one use");
}

void prepare(Source& source, bool drop) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1208, {1});
    check_native(pet(ctx, kFoe).skills[0], 5, {kAttack, 100, -1});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 140 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0, "the true 36562 attack is loaded with its full original effect");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, drop ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], drop ? -1 : 0, "actual Growl established the expected reversal input");
    const int hp = pet(ctx, kFoe).hp();
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < hp && move.pp == pp - 1, "the real attack landed and spent PP");
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], drop ? 1 : 0, "only a true drop is reversed into a positive stage");
    if (drop) check_seal(ctx);
    else CHECK(!seal(ctx), "no negative stage means no conditional seal");
}

int blocked(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kOwner && e.target == kFoe &&
               e.amount == 1208 && e.blocked && e.grant_id > 0;
    });
}

void test_reversal() {
    Source negative(fixture(), 1234u);
    prepare(negative, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both duels established exactly the same live 1208 ticket");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_seal(replay);
    parked.matches(replay, "the cloned decision retained its one-use seal and reversal");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1, "only the sibling selected the reserve");
    check_seal(other);
    const auto alternate_from = other.tape_.samples().size();
    const int alternate_hp = pet(other, kOwner).hp();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill, 2);
    fresh_decision(other);
    CHECK(pet(other, kOwner).hp() == alternate_hp && blocked(other, alternate_from) == 1 && !seal(other),
          "the switched reserve spends the original side's attack seal; the caster stayed in stage");
    parked.matches(root, "the alternate target consumed only its own copy of the ticket");
    parked.matches(replay, "the alternate target did not modify the replay's decision");
    const Checkpoint switched(other);

    for (int slot : {1, 2, 2}) {
        const int hp = pet(replay, kOwner).hp();
        const int pp = pet(replay, kFoe).skills[slot].pp;
        const auto from = replay.tape_.samples().size();
        const bool should_block = (slot == 2 && seal(replay));
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, Action::SelectSkill, slot);
        fresh_decision(replay);
        control.matches(direct.context(), "the cloned attempt did not advance direct play");
        parked.matches(root, "none of the replay attempts consumes the source's ticket");
        switched.matches(other, "the other target remains independent");
        CHECK_EQ(blocked(replay, from), should_block ? 1 : 0, "exactly the first actual attack is stopped by 1208");
        CHECK_EQ(pet(replay, kFoe).skills[slot].pp, pp - 1, "every actual attribute or attack choice spends PP");
        if (slot == 1) {
            CHECK(replay.ability_levels[kFoe][kSpeed] == 2 && pet(replay, kOwner).hp() == hp,
                  "the genuine attribute executes without consuming the attack-only ticket");
            check_seal(replay);
        } else {
            CHECK(!seal(replay) && (pet(replay, kOwner).hp() == hp) == should_block,
                  "the blocked attack does no red damage, and the next one lands");
        }
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, Action::SelectSkill, slot);
        Checkpoint(direct.context()).matches(replay, "real PP, red damage, stages, tickets, RNG and tape match direct play");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_reversal();
}
