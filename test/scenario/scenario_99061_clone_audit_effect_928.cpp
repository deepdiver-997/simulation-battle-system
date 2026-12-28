// Effect 928: DB move 19560 carries [928:1; 843:2,1]. It must
// genuinely break an effect before granting the one-use Modern ward.
// The real parsed 38364 separates consuming the ward from applying paralysis.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 19560;
constexpr int kCritical = 20500;
constexpr int kPressure = 38364;
constexpr int kBasic = 10037;
constexpr int kPara = static_cast<int>(AbnormalStatusId::Paralysis);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 2400);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 150, 100, 2400);
    const auto foe = scenario::make_pet(3, "audit fixture", {kCritical, kPressure, kBasic, kBasic, kBasic}, 100, 100, 2400);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const RuleTicket* ward(const BattleContext& ctx) {
    const RuleTicket* found = nullptr;
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id != 928) continue;
        CHECK(!found && ticket.category == RuleCategory::IMMUNE && ticket.target == kOwner &&
                  ticket.subtype == static_cast<int>(ImmunityType::ANOMALY) && ticket.source_owner == kOwner &&
                  ticket.remaining_rounds == 0 && ticket.remaining_counts == 1 &&
                  ticket.tier == static_cast<int>(ImmunityTier::Modern) && !ticket.condition,
              "the original break-success grant is a data-only one-use Modern ward");
        found = &ticket;
    }
    return found;
}

bool live(const BattleContext& ctx, int id, int side, State timing) {
    return std::ranges::any_of(ctx.skills_effects.at(timing, side), [&](const auto& entry) {
        const auto& node = entry.second;
        return node.getEffectId() == id && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
               node.valid_id_ == ctx.round_effect_valid_id[side];
    });
}

void prepare(Source& source, bool establish_window) {
    auto& ctx = source.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    const auto& nodes = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && nodes.size() == 2 && nodes[0].effect.id == 928 && nodes[1].effect.id == 843,
          "use both clauses of the original carrier");
    CHECK((nodes[0].effect.args.owned_int_args.size() == 3 && nodes[0].effect.args.owned_int_args[2] == 1 &&
           nodes[1].effect.args.owned_int_args.size() == 4 && nodes[1].effect.args.owned_int_args[2] == 2 &&
           nodes[1].effect.args.owned_int_args[3] == 1 && EffectFactory::is_clone_audited(nodes[0].effect) &&
           EffectFactory::is_clone_audited(nodes[1].effect)), "preserve both audited functions and the original DB parameters");
    check_native(ctx.getPet(kFoe).skills[0], 58, {2});
    const auto& pressure = ctx.getPet(kFoe).skills[1].effectBranches().at(SkillExecResult::HIT);
    CHECK(pressure.size() == 1 && pressure.front().effect.id == 1798 &&
              Skills::is_parsed_unit_effect(pressure.front().effect), "the real pressure skill keeps its parsed anomaly");
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, establish_window ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(live(ctx, 58, kFoe, State::BATTLE_ROUND_START), establish_window, "only the true setup opens a breakable window");
    const auto begin = ctx.tape_.samples().size();
    const int hp = ctx.getPet(kFoe).hp();
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && ctx.getPet(kFoe).hp() < hp, "the complete attack was used and landed damage");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    }), establish_window ? 1 : 0, "only a real success emits the break");
    CHECK((ward(ctx) != nullptr) == establish_window, "only a real success grants 928, independently of 843");
    CHECK(!live(ctx, 58, kFoe, State::BATTLE_ROUND_START) && live(ctx, 843, kOwner, State::BATTLE_FIRST_MOVE_RIGHT),
          "the companion priority is live regardless of the successful break");
}

void test_ward() {
    Source no_window(fixture(), 1234u);
    prepare(no_window, false);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother, true);
    prepare(direct, true);
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "the direct battle reached the same warded decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(ward(replay), "928 clone materialized the nondefault break-success ward in rule_center_");
    parked.matches(replay, "the branch retains the live count and priority companion");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(sibling->context());
    CHECK(sibling->context().on_stage[kOwner] == 1 && !ward(sibling->context()), "only the switched sibling loses its grant");
    parked.matches(ctx, "switching in a sibling never removes the mother's ward");
    const Checkpoint swapped(sibling->context());

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "the clone cannot advance the direct control");
        parked.matches(ctx, "the source keeps its one-use ward and HP");
        swapped.matches(sibling->context(), "the switched sibling remains independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed direct and cloned pressure rounds match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly slots agree");
    };
    for (const bool first : {true, false}) {
        const int round = replay.roundCount;
        const auto from = replay.tape_.samples().size();
        both(kOwner, Action::Skip);
        both(kFoe, Action::SelectSkill, 1);
        fresh_decision(replay);
        const auto expected = first ? EventType::EVENT_ANOMALY_IMMUNED : EventType::EVENT_ANOMALY_APPLIED;
        CHECK_EQ(count_events(replay, from, [expected](const BattleEvent& e) {
            return e.type == expected && e.actor == kFoe && e.target == kOwner && e.amount == kPara;
        }), 1, "first use consumes the ward, second use lands the real Modern anomaly");
        CHECK(!ward(replay) && ward(ctx), "only the branch spent the one count");
        CHECK_EQ(replay.get_abnormal_status_end_round(kOwner, kPara), first ? 0 : round + 2,
                 "actual copied immunity count controls whether a timer is written");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ward();
}
