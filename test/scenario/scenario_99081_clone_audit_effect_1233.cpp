// Effect 1233: real 36600 [781,1233]/[2,25,5,45] retains its full
// round-break clause. Its per-side use count ramps nominal drain up to 45%.
#include "clone_audit_stored_checkpoint.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 36600;
constexpr int kPriority = 28469;
constexpr int kBasic = 10037;
constexpr int kUses = 990123310 + kOwner;
constexpr int kOwnMax = 5000;
constexpr int kFoeMax = 4000;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kOwnMax);
    owner.hp() = 3200;
    const auto foe = scenario::make_pet(2, "audit fixture", {kPriority, kBasic, kBasic, kBasic, kBasic}, 100, 100, kFoeMax);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, kFoeMax);
    const auto last = scenario::make_pet(4, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, last, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.power == 95 && move.must_hit && move.priority == 3 && move.accuracy == 96,
          "use the complete original 36600 attack and its real PP and priority");
    const auto& effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK_EQ(effects.size(), 2u, "both original DB clauses assembled");
    for (const auto& item : effects) {
        const auto& e = item.effect;
        const auto& ints = e.args.owned_int_args;
        CHECK(EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra,
              "both native effects use admitted identities and owned data");
        CHECK((e.id == 781 && ints.size() == 3 && ints[2] == 2) ||
                  (e.id == 1233 && ints.size() == 5 && ints[2] == 25 && ints[3] == 5 && ints[4] == 45),
              "both real 781 and 1233 argument slices are unchanged");
    }
    CHECK(effects[0].effect.id != effects[1].effect.id, "both real effect ids are present");
}

struct Probe {
    int owner_hp;
    int target_hp;
    int use_pp;
    std::size_t from;
    Probe(const BattleContext& ctx, int target)
        : owner_hp(pet(ctx, kOwner).hp()), target_hp(ctx.seerRobot[kFoe].elfPets[target].hp()),
          use_pp(pet(ctx, kOwner).skills[0].pp), from(ctx.tape_.samples().size()) {}
};

void check_drain(const BattleContext& ctx, const Probe& before, int target, int uses, int pct) {
    fresh_decision(ctx);
    CHECK(battle_int_slot(ctx, kUses) == uses, "the real ramp advances the authoritative typed counter");
    CHECK_EQ(ctx.on_stage[kFoe], target, "the drain uses the actual selected enemy slot");
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, before.use_pp - 1, "the real carrier spent a PP");
    const int amount = kFoeMax * pct / 100;
    int red = 0, pink = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
            else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE) && e.amount == amount && red == 0,
                      "the exact nominal percent-value drain is delivered before the real attack damage");
                ++pink;
            }
        }
    }
    CHECK(red > 0 && pink == 1, "the full offensive carrier landed both segments");
    CHECK_EQ(pet(ctx, kFoe).hp(), before.target_hp - red - amount, "actual target HP reconciles both damage sources");
    CHECK_EQ(pet(ctx, kOwner).hp(), std::min(kOwnMax, before.owner_hp + amount), "the original nominal heal saturates at max HP");
}

void prepare(Source& source) {
    auto& ctx = source.context();
    check_carrier(ctx);
    check_native(pet(ctx, kFoe).skills[0], 843, {4, 2});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.skills_effects.active_round_count(kFoe), 1, "the true foe skill created a live 843 window");
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const Probe before(ctx, 0);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_drain(ctx, before, 0, 1, 25);
    CHECK_EQ(ctx.round_effect_valid_id[kFoe], epoch + 1, "the intact companion 781 actually broke the opponent's window");
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [](const RuleTicket& e) {
        return e.source_effect_id == 781 && e.category == RuleCategory::SEAL && e.target == kFoe;
    }), "the intact companion also issued its real hit-invalid attribute rule");
}

void test_ramp() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const StoredCheckpoint parked(root);
    parked.matches(direct.context(), "direct play reached the same first drain and live companion state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(battle_int_slot(replay, kUses) == 1, "1233 clone materialized the actual nonzero ramp count in plugin_storage");
    parked.matches(replay, "the branch kept the first typed count and companion rule");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const Probe sib_before(other, 2);
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::ChoosePet, 2);
    check_drain(other, sib_before, 2, 2, 30);
    parked.matches(root, "the sibling's distinct drain did not increase the source's counter");
    parked.matches(replay, "the sibling's distinct target did not increase replay's count");
    const StoredCheckpoint sibling_parked(other);

    for (const auto [target, uses, pct] : std::array<std::array<int, 3>, 5>{{{0, 2, 30}, {1, 3, 35}, {1, 4, 40}, {2, 5, 45}, {2, 6, 45}}}) {
        const Probe before(replay, target);
        const Action action = replay.on_stage[kFoe] == target ? Action::Skip : Action::ChoosePet;
        const StoredCheckpoint control(direct.context());
        submit(*fork, kOwner, Action::SelectSkill);
        submit(*fork, kFoe, action, target);
        check_drain(replay, before, target, uses, pct);
        control.matches(direct.context(), "the replay did not advance independent direct play");
        parked.matches(root, "the original typed count, HP and PP remained unchanged");
        sibling_parked.matches(other, "the alternate target and its separate count remained unchanged");
        submit(direct, kOwner, Action::SelectSkill);
        submit(direct, kFoe, action, target);
        StoredCheckpoint(direct.context()).matches(replay, "same-seed targets and casts agree on exact integer state, HP, PP, RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ramp();
}
