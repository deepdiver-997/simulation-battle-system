// Effect 877: the full 25636 [585,877,532,693] gains the extra all-slot
// stage only on a genuine first action. All three sibling clauses stay in play.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 25636, kBasic = 10037, kQuick = 10008;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 220, 100, 4000);
    owner.hp() -= 900;
    const auto reserve = scenario::make_pet(2, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 180, 100, 4000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kQuick, kBasic, kBasic, kBasic}, 100, 100, 4500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void stages(const BattleContext& ctx, int level) {
    for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
        CHECK_EQ(ctx.ability_levels[kOwner][i], level, "877 clone materialized the actual first-move all-slot gain");
    }
}

bool live(const BattleContext& ctx, State timing, int effect) {
    return std::ranges::any_of(ctx.skills_effects.at(timing, kOwner), [&](const auto& item) {
        const auto& n = item.second;
        return n.getEffectId() == effect && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
               n.valid_id_ == ctx.round_effect_valid_id[kOwner];
    });
}

void cast(auto& duel, int opposing_slot, int level) {
    const auto& ctx = duel.context();
    const int pp = pet(ctx, kOwner).skills[0].pp;
    const int foe_pp = pet(ctx, kFoe).skills[opposing_slot].pp;
    const auto from = ctx.tape_.samples().size();
    submit(duel, kOwner, Action::SelectSkill);
    submit(duel, kFoe, Action::SelectSkill, opposing_slot);
    fresh_decision(ctx);
    CHECK(pet(ctx, kOwner).skills[0].pp == pp - 1 && pet(ctx, kFoe).skills[opposing_slot].pp == foe_pp - 1,
          "both real moves were used and paid natural PP");
    CHECK_EQ(ctx.is_second_mover(kOwner), opposing_slot == 1, "the natural +1 opposing priority really changes the caster's order");
    std::vector<int> order;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) if (e.type == EventType::EVENT_SKILL_USED) order.push_back(e.actor);
    }
    CHECK((order == (opposing_slot == 1 ? std::vector{kFoe, kOwner} : std::vector{kOwner, kFoe})),
          "real skill-use tape confirms which caster acted first");
    stages(ctx, level);
    CHECK(live(ctx, State::BATTLE_FIRST_AFTER_ACTION, 532) && live(ctx, State::BATTLE_SECOND_AFTER_ACTION, 532) &&
              live(ctx, State::BATTLE_ROUND_START, 693), "all original healing and damage companions still registered their genuine live nodes");
}

void prepare(Source& source, int foe_slot) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit &&
              move.priority == 0 && hit.size() == 4 && pet(ctx, kFoe).skills[1].priority == 1,
          "the full 25636 has all original native clauses and the rival has its genuine +1 priority probe");
    const auto clause = [&](int i, int id, std::vector<int> args) {
        const auto& e = hit[i].effect;
        CHECK(e.id == id && e.args.owned_int_args == args && !Skills::is_parsed_unit_effect(e) &&
                  EffectFactory::is_clone_audited(e) && !e.args.extra, "the complete native clause retains actual DB args for " << id);
    };
    clause(0, 585, {kOwner, kFoe, 1, 1, 1, 1, 1, 1});
    clause(1, 877, {kOwner, kFoe, 1});
    clause(2, 532, {kOwner, kFoe, 4, 3});
    clause(3, 693, {kOwner, kFoe, 2, 100});
    cast(source, foe_slot, foe_slot == 1 ? 1 : 2);
}

void test_first() {
    Source slower(fixture(), 1234u);
    prepare(slower, 1);
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother, 0);
    prepare(direct, 0);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "two original first actions produced the same real stages and companion nodes");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    stages(replay, 2);
    parked.matches(replay, "the original first-action boost and all companion state carried over exactly");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kOwner], 1, "only the alternate branch selected its replacement caster");
    stages(other, 0);
    cast(*sibling, 1, 1);
    parked.matches(root, "the second-moving reserve did not change the original first-action result");
    parked.matches(replay, "the alternate reserve did not advance the replay");
    const Checkpoint switched(other);

    for (const auto [foe_slot, level] : std::array<std::pair<int, int>, 3>{{{0, 4}, {1, 5}, {1, 6}}}) {
        const Checkpoint before(direct.context());
        cast(*fork, foe_slot, level);
        before.matches(direct.context(), "the cloned continuation never advances independent direct play");
        parked.matches(root, "later acts do not change the original stage and effect snapshots");
        switched.matches(other, "the separate replacement keeps its own later move order and stage gains");
        cast(direct, foe_slot, level);
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, stages, time buckets, RNG and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_first();
}
