// Effect 1960: the full 38502 [1208,883,1960] grants a data-only protection
// at the existing after-defeating timing. Its two other native clauses stay in the duel.
#include "clone_audit_stored_checkpoint.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 38502, kBoost = 20010, kClear = 10998, kBasic = 10037;
constexpr int kHp = 3500, kAttack = 0;

std::array<SeerRobot, 2> fixture(bool fragile) {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBoost, kBasic, kBasic, kBasic}, 200, 140, kHp);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBoost, kBasic, kBasic, kBasic}, 180, 100, kHp);
    auto foe = scenario::make_pet(3, "audit fixture", {kClear, kBasic, kBasic, kBasic, kBasic}, 100, 100, kHp);
    if (fragile) foe.hp() = 40;
    const auto next_foe = scenario::make_pet(4, "audit fixture", {kClear, kBasic, kBasic, kBasic, kBasic}, 90, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, next_foe, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const RuleTicket* protection(const BattleContext& ctx) {
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id == 1960 && !ctx.rule_center_.is_expired(t, ctx.roundCount)) return &t;
    }
    return nullptr;
}

void check_protection(const BattleContext& ctx) {
    const auto* ticket = protection(ctx);
    CHECK(ticket, "1960 clone materialized the actual post-attack stat protection ticket");
    CHECK(ticket->category == RuleCategory::IMMUNE && ticket->subtype == static_cast<int>(ImmunityType::STAT_CLEAR) &&
              ticket->source_owner == kOwner && ticket->target == kOwner && ticket->scope == EffectScope::ON_STAGE &&
              !ticket->condition,
          "the full DB carrier leaves original data-only continuous protection at the decision");
    CHECK(ticket->remaining_rounds == 2 && ticket->register_round == ctx.roundCount - 1,
          "the original stored two-round span covers only one more decision round");
}

void check_carrier(const Skills& move) {
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 97 &&
              move.must_hit && hit.size() == 3, "use the complete DB carrier including both companions and a true unavoidable attack");
    const auto check = [&](int i, int id, std::vector<int> args) {
        const auto& e = hit[i].effect;
        CHECK(e.id == id && !e.args.extra && !Skills::is_parsed_unit_effect(e) && EffectFactory::is_clone_audited(e) &&
                  e.args.owned_int_args == args, "the original exact SQLite clause is retained for " << id);
    };
    check(0, 1208, {kOwner, kFoe, 1});
    check(1, 883, {kOwner, kFoe, 10, 50});
    check(2, 1960, {kOwner, kFoe, 2});
    CHECK(hit[2].registerState == State::BATTLE_AFTER_DEFEATING_OPPONENT, "the original 1960 registration timing is unchanged");
}

void prepare(Source& source, bool knockout) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_carrier(move);
    check_native(pet(ctx, kOwner).skills[1], 4, {kAttack, 100, 2});
    check_native(pet(ctx, kFoe).skills[0], 33, {});
    submit(source, kOwner, Action::SelectSkill, 1);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], 2, "actual Swords Dance sets the positive stage protected by the ticket");
    CHECK(!protection(ctx), "there is no ticket before using the authentic carrier");
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    CHECK_EQ(move.pp, pp - 1, "the actual full carrier spent PP");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_DEATH && e.target == kFoe;
    }), knockout ? 1 : 0, "the actual attack did or did not KO the original target");
    if (knockout) {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input(), "the real defeated side must replace its pet before the decision");
        submit(source, kFoe, Action::ChoosePet, 1);
        fresh_decision(ctx);
        CHECK(ctx.on_stage[kFoe] == 1 && pet(ctx, kFoe).hp() == 2700 && battle_int_slot(ctx, 88300001) == 0,
              "the unchanged 883 clause consumed its actual 10% pool on the replacement");
    } else {
        fresh_decision(ctx);
        CHECK(ctx.on_stage[kFoe] == 0 && pet(ctx, kFoe).hp() < kHp && battle_int_slot(ctx, 88300001) == 10,
              "the non-KO attack landed; its companion's pool is still pending without an entry");
    }
    // The existing timing runs even without the KO; preserve that observed behavior here.
    check_protection(ctx);
}

void test_ticket() {
    Source survives(fixture(false), 1234u);
    prepare(survives, false);
    Source mother(fixture(true), 1234u);
    Source direct(fixture(true), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    const auto& root = mother.context();
    const StoredCheckpoint parked(root);
    parked.matches(direct.context(), "both real games replaced the defeated pet and kept the live protection");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_protection(replay);
    parked.matches(replay, "the branch keeps the original positive stage, ticket and 883 state");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !protection(other) && other.ability_levels[kOwner][kAttack] == 0,
          "the alternate user switched away from the original stat protection and stage");
    parked.matches(root, "the alternate switch did not discard the original ticket");
    parked.matches(replay, "the alternate switch did not advance replay");
    const StoredCheckpoint switched(other);

    for (bool protected_hit : {true, false, false}) {
        const int hp = pet(replay, kOwner).hp();
        const int pp = pet(replay, kFoe).skills[0].pp;
        const StoredCheckpoint control(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, Action::SelectSkill);
        fresh_decision(replay);
        control.matches(direct.context(), "replay did not advance the independent control");
        parked.matches(root, "repeated attacks did not age or change the parked original ticket");
        switched.matches(other, "the separate switched target remained independent");
        CHECK(pet(replay, kOwner).hp() < hp && pet(replay, kFoe).skills[0].pp == pp - 1,
              "the authentic stage-clearing attack hit and paid PP even when clearing was prevented");
        CHECK_EQ(replay.ability_levels[kOwner][kAttack], protected_hit ? 2 : 0,
                 "the actual clear is stopped inside the window only; following attacks clear the stage");
        CHECK(!protection(replay), "the timed immunity has elapsed after the first following round");
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, Action::SelectSkill);
        StoredCheckpoint(direct.context()).matches(replay, "true turns match HP, PP, stages, tickets, storage, buckets, RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ticket();
}
