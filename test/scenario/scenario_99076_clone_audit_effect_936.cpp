// Effect 936: complete real 28278 [191,936,776] rolls guaranteed
// Paralysis. A real 1440 Modern ward makes application fail, so 936
// instead creates a data-only two-round attribute seal. No clauses removed.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 28278;
constexpr int kWard = 28169;
constexpr int kAttack = 10037;
constexpr int kAgility = 20017;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr int kParalysis = static_cast<int>(AbnormalStatusId::Paralysis);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 100, 3000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 180, 100, 3000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kWard, kAgility, kAttack, kAttack, kAttack}, 100, 100, 3000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit,
          "whole unchanged DB carrier 28278");
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(hit.size(), 3u, "the skill keeps the 191 and 776 sibling clauses");
    const auto clause = [&](int i, int id, std::initializer_list<int> args) {
        const auto& e = hit[i].effect;
        CHECK(e.id == id && !Skills::is_parsed_unit_effect(e) && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && e.args.owned_int_args.size() == args.size() + 2 &&
                  std::equal(args.begin(), args.end(), e.args.owned_int_args.begin() + 2),
              "the original raw arguments survived native assembly for " << id);
    };
    clause(0, 191, {4});
    clause(1, 936, {100, kParalysis, 2});
    clause(2, 776, {2});
}

const RuleTicket* seal(const BattleContext& ctx) {
    for (const auto& entry : ctx.rule_center_.entries()) if (entry.source_effect_id == 936) return &entry;
    return nullptr;
}

void check_seal(const BattleContext& ctx) {
    const auto* ticket = seal(ctx);
    CHECK(ticket, "936 clone materialized the failed-anomaly attribute seal in rule_center_");
    CHECK(ticket->category == RuleCategory::SEAL && ticket->subtype == static_cast<int>(SealKind::SEAL_ATTRIBUTE) &&
              ticket->source_owner == kOwner && ticket->target == kFoe && ticket->scope == EffectScope::ON_STAGE &&
              ticket->remaining_counts == 0 && ticket->remaining_rounds == 1 && !ticket->condition,
          "fallback is a two-round duration rule with one remaining round at the fork, not a one-use ticket");
}

void prepare(Source& source, bool ward) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_carrier(move);
    check_native(pet(ctx, kFoe).skills[1], 4, {kSpeed, 100, 2});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, ward ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.is_immune(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kParalysis), ward,
             "real 28169 creates the only relevant Modern immunity before the carrier is used");
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the authentic 28278 spent a PP");
    CHECK(ctx.is_immune(kOwner, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kParalysis),
          "the unchanged 191 sibling granted the owner's own immunity");
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kParalysis), !ward, "real Paralysis lands exactly when application is not warded");
    if (ward) {
        check_seal(ctx);
        CHECK(!ctx.is_immune(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kParalysis),
              "the opposing 1440 count was consumed by the authentic 936 attempt");
    } else {
        CHECK(!seal(ctx), "successful status application must not issue the fallback seal");
    }
}

void test_fallback() {
    Source unwarded(fixture(), 1234u);
    prepare(unwarded, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent play reached the same real fallback rule");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_seal(replay);
    parked.matches(replay, "the branch kept the rule and the accompanying skill windows");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int hp = pet(other, kOwner).hp();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::SelectSkill, 2);
    fresh_decision(other);
    CHECK(pet(other, kOwner).hp() < hp && !seal(other), "red attacks go through the attribute-only rule and time expires");
    parked.matches(root, "the attacking sibling did not tick the mother");
    parked.matches(replay, "the attacking sibling did not tick the replay");
    const Checkpoint sibling_parked(other);

    for (bool blocked : {true, false}) {
        const int speed = replay.ability_levels[kFoe][kSpeed];
        const int pp = pet(replay, kFoe).skills[1].pp;
        const auto from = replay.tape_.samples().size();
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, Action::Skip);
        submit(*fork, kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        control.matches(direct.context(), "the fork did not advance the same-seed control");
        parked.matches(root, "the original seal and companions remained parked");
        sibling_parked.matches(other, "only replay received the attribute probe");
        submit(direct, kOwner, Action::Skip);
        submit(direct, kFoe, Action::SelectSkill, 1);
        Checkpoint(direct.context()).matches(replay, "direct play agrees on the attempted real attribute actions");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK_EQ(count_events(replay, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kOwner && e.target == kFoe &&
                   e.amount == 936 && e.blocked && e.grant_id > 0;
        }), blocked ? 1 : 0, "the fallback ticket actually blocked the first attribute use only");
        CHECK_EQ(replay.ability_levels[kFoe][kSpeed], speed + (blocked ? 0 : 2), "the real attribute effect resumes after expiry");
        CHECK_EQ(pet(replay, kFoe).skills[1].pp, pp - 1, "both genuine attribute attempts paid PP");
        CHECK(!seal(replay), "the duration ticket expired after the sealed round");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_fallback();
}
