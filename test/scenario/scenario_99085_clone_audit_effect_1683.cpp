// Effect 1683: real 29086 [191,1683,433] protects active stat boosts.
// Both grants reuse one alias: only STAT_CLEAR stays registered, and both
// clear and outgoing transfer consult it in the current engine.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 29086;
constexpr int kBoost = 20010;
constexpr int kClear = 10998;
constexpr int kTransfer = 31836;
constexpr int kBasic = 10037;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kDefense = static_cast<int>(NumericalPropertyIndex::DEFENSE);
constexpr int kSpecialDefense = static_cast<int>(NumericalPropertyIndex::SPECIAL_DEFENSE);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBoost, kBasic, kBasic, kBasic}, 200, 100, 3500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 170, 100, 3500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kClear, kTransfer, kBasic, kBasic, kBasic}, 100, 100, 3500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 95,
          "the whole 29086 carrier retains its real DB properties");
    const auto& effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(effects.size(), 3u, "both of 1683's companions stay installed");
    const auto clause = [&](int i, int id, std::initializer_list<int> args) {
        const auto& e = effects[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  e.args.owned_int_args.size() == args.size() + 2 &&
                  std::equal(args.begin(), args.end(), e.args.owned_int_args.begin() + 2),
              "all exact DB arguments survived for clause " << id);
    };
    clause(0, 191, {4});
    clause(1, 1683, {3});
    clause(2, 433, {3, 0, 2, 0, 2, 0, 0});
}

bool protected_against(const BattleContext& ctx, ImmunityType type) {
    return ctx.is_immune(kOwner, type, State::BATTLE_FIRST_SKILL_EFFECT);
}

void check_ticket(const BattleContext& ctx, int start) {
    int clear = 0;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != 1683) continue;
        CHECK(t.category == RuleCategory::IMMUNE && t.target == kOwner && t.source_owner == kOwner &&
                  t.scope == EffectScope::ON_STAGE && t.register_round == start && t.remaining_rounds == 3 &&
                  t.remaining_counts == 0 && t.immunity_alias == 1683 &&
                  !t.condition && !t.anomaly_roll && !t.anomaly_condition,
              "the actual source-tagged absolute window is pure data");
        CHECK_EQ(t.subtype, static_cast<int>(ImmunityType::STAT_CLEAR), "the second grant refreshed the first entry under the same alias");
        ++clear;
    }
    CHECK_EQ(clear, 1, "1683 clone materialized the actual boost-protection rule in rule_center_");
    CHECK(protected_against(ctx, ImmunityType::STAT_CLEAR) && !protected_against(ctx, ImmunityType::STAT_BOOST),
          "there is no independent STAT_BOOST rule under the reused alias");
}

int prepare(Source& source) {
    auto& ctx = source.context();
    check_carrier(pet(ctx, kOwner).skills[0]);
    check_native(pet(ctx, kOwner).skills[1], 4, {kAttack, 100, 2});
    check_native(pet(ctx, kFoe).skills[0], 33, {});
    check_native(pet(ctx, kFoe).skills[1], 1044, {2});
    submit(source, kOwner, Action::SelectSkill, 1);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], 2, "a prior real stat skill gives Attack independent of the 433 companion");
    const int start = ctx.roundCount;
    const int pp = pet(ctx, kOwner).skills[0].pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "the complete real carrier spent PP");
    check_ticket(ctx, start);
    CHECK(ctx.ability_levels[kOwner][kDefense] == 2 && ctx.ability_levels[kOwner][kSpecialDefense] == 2,
          "the intact 433 companion applied its original immediate double-defense stages");
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [](const RuleTicket& t) {
        return t.source_effect_id == 191 && t.target == kOwner;
    }), "the independent 191 sibling also issued its true rules");
    return start;
}

void test_protection() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int start = prepare(mother);
    const int direct_start = prepare(direct);
    CHECK_EQ(direct_start, start, "independent play reached the same actual protection");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the same seed and moves produced the identical protected decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_ticket(replay, start);
    parked.matches(replay, "the copy retained the real protection ticket and both other clauses");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !protected_against(other, ImmunityType::STAT_CLEAR) &&
              !protected_against(other, ImmunityType::STAT_BOOST), "the actual replacement pet did not inherit either rule");
    parked.matches(root, "the sibling did not clear the original protective tickets");
    parked.matches(replay, "the sibling did not clear the other branch's tickets");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe, int owner_slot = 0, int foe_slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, owner, owner_slot);
        submit(*fork, kFoe, foe, foe_slot);
        fresh_decision(replay);
        before.matches(direct.context(), "the fork did not advance independent play");
        parked.matches(root, "no later clear or transfer affected the mother");
        switched.matches(other, "the alternate branch's switch stayed independent");
        submit(direct, kOwner, owner, owner_slot);
        submit(direct, kFoe, foe, foe_slot);
        Checkpoint(direct.context()).matches(replay, "actual clear and transfer pressure give equal HP, PP, statuses, levels, buckets and events");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    both(Action::Skip, Action::SelectSkill);
    CHECK(replay.ability_levels[kOwner][kAttack] == 2 && replay.ability_levels[kOwner][kDefense] == 4,
          "real 33 could not clear boosts; the 433 tick remained active");
    const int hp = pet(replay, kOwner).hp();
    both(Action::Skip, Action::SelectSkill, 0, 1);
    CHECK(pet(replay, kOwner).hp() < hp && replay.ability_levels[kOwner][kAttack] == 2 &&
              replay.ability_levels[kOwner][kDefense] == 6 && replay.ability_levels[kFoe][kAttack] == 0,
          "real 1044 hit but could not transfer the protected stages");
    CHECK(!protected_against(replay, ImmunityType::STAT_CLEAR) && !protected_against(replay, ImmunityType::STAT_BOOST),
          "the shared protection expires on the original boundary");
    both(Action::Skip, Action::SelectSkill);
    CHECK(replay.ability_levels[kOwner][kAttack] == 0 && replay.ability_levels[kOwner][kDefense] == 0,
          "the genuine clear works after expiry");
    both(Action::SelectSkill, Action::Skip, 1);
    CHECK_EQ(replay.ability_levels[kOwner][kAttack], 2, "a new real boost supplies a transfer target");
    both(Action::Skip, Action::SelectSkill, 0, 1);
    CHECK(replay.ability_levels[kOwner][kAttack] == 0 && replay.ability_levels[kFoe][kAttack] == 2,
          "the real transfer works once its separate protection is gone");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_protection();
}
