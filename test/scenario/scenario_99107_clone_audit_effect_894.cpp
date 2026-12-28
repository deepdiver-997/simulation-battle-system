// Effect 894: full 24742 [885,191,894] drains fixed damage, doubled
// only below the foe's HP, and restores only the HP actually lost by it.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 24742;
constexpr int kBasic = 10037;
constexpr int kMax = 3000;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() = 1300;
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, kMax);
    reserve.hp() = 1000;
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_carrier(const Skills& move) {
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 100,
          "the full authentic 24742 remains a guaranteed attribute use");
    const auto& nodes = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(nodes.size(), 3u, "all of the original 885, 191, 894 clauses are present");
    const auto clause = [&](int i, int id, int arg) {
        const auto& e = nodes[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  e.args.owned_int_args.size() == 3 && e.args.owned_int_args[2] == arg,
              "the exact native DB clause and argument remains intact for " << id);
    };
    clause(0, 885, 1);
    clause(1, 191, 5);
    clause(2, 894, 200);
}

struct Probe {
    int own_hp;
    int foe_hp;
    int stages;
    int pp;
    std::size_t from;
    Probe(const BattleContext& ctx, int target)
        : own_hp(pet(ctx, kOwner).hp()), foe_hp(ctx.seerRobot[kFoe].elfPets[target].hp()), stages(ctx.ability_levels[kOwner][0]),
          pp(pet(ctx, kOwner).skills[0].pp), from(ctx.tape_.samples().size()) {}
};

void check_drained(const BattleContext& ctx, const Probe& before, int target, int received) {
    fresh_decision(ctx);
    CHECK_EQ(ctx.on_stage[kFoe], target, "the genuine drain uses the actual target slot");
    CHECK_EQ(pet(ctx, kFoe).hp(), before.foe_hp - received, "total actual foe HP loss equals the fixed segment");
    CHECK_EQ(pet(ctx, kOwner).hp(), std::min(kMax, before.own_hp + received), "healing equals actual fixed HP lost, not raw attempted damage");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], received, "the actual heal ledger agrees with the real drain amount in the fixture");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, before.pp - 1, "the genuine attribute cast spent PP");
    CHECK_EQ(ctx.ability_levels[kOwner][0], before.stages + (before.own_hp > before.foe_hp ? 2 : 1),
             "the untouched 885 companion still observes its own opposite HP comparison");
    CHECK_EQ(count_events(ctx, before.from, [&](const BattleEvent& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.target != kFoe) return false;
        CHECK(e.actor == kOwner && e.amount == received && e.damage_kind == static_cast<int>(DamageKind::FIXED),
              "the authentic move only landed the observed fixed damage, never a red attack segment");
        return true;
    }), received > 0 ? 1 : 0, "the actual damage event accompanies only a landed drain");
}

void cast(Source& source) {
    auto& ctx = source.context();
    check_carrier(pet(ctx, kOwner).skills[0]);
    const Probe before(ctx, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_drained(ctx, before, 0, 400);
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [](const RuleTicket& t) {
        return t.source_effect_id == 191 && t.target == kOwner;
    }), "original 191 sibling created its real active tickets");
}

void test_drain() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    cast(mother);
    cast(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same genuine doubled fixed drain");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], 400, "894 clone materialized the actual doubled drain heal in ws");
    parked.matches(replay, "the clone retained the documented actual heal, stages, and companion tickets");

    auto sibling = mother.clone();
    auto& other = sibling->context();
    CHECK(other.grant_immunity(kFoe, ImmunityType::PINK_DAMAGE, coverage_all(), 0, 1, 0, false) > 0,
          "a genuine data-only pink ward in this branch isolates received damage from nominal 400");
    const Probe warded(other, 0);
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::Skip);
    check_drained(other, warded, 0, 0);
    parked.matches(root, "the opposing ward in the sibling did not change the source");
    parked.matches(replay, "the opposing ward in the sibling did not change the replay");
    const Checkpoint sibling_parked(other);

    const auto both = [&](Action owner, Action foe, int slot) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe, slot);
        fresh_decision(replay);
        control.matches(direct.context(), "the fork never advances direct play");
        parked.matches(root, "a different drain amount did not mutate source HP or the heal ledger");
        sibling_parked.matches(other, "warded HP and companion stages stayed isolated");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe, slot);
        Checkpoint(direct.context()).matches(replay, "same real damage and recovery, levels, PP, timers, RNG and buckets agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    const int hp = pet(replay, kOwner).hp();
    both(Action::Skip, Action::Skip, 0);
    CHECK(pet(replay, kOwner).hp() == hp && replay.ws.last_heal_amount[kOwner] == 0, "the immediate drain never repeats on a skipped round");
    const Probe above(replay, 1);
    both(Action::SelectSkill, Action::ChoosePet, 1);
    check_drained(replay, above, 1, 200);
    const Probe again(replay, 1);
    both(Action::SelectSkill, Action::Skip, 0);
    check_drained(replay, again, 1, 200);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_drain();
}
