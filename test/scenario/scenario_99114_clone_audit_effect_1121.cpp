// Effect 1121: real 26527 [191,1005,1121] / [4,2,1,50] protects the next
// incoming pink segment, not a red hit. Real 19781 [93] / [100,250] gives
// repeatable fixed pink plus ordinary red. The reference never uses cloning.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kCarrier = 26527;
constexpr int kPinkRed = 19781;
constexpr int kRedOnly = 10037;
constexpr int kPinkSlot = 0;
constexpr int kRedSlot = 1;
constexpr int kHp = 4000;
constexpr int kMissing = 300;
constexpr int kFullPink = 250;
constexpr int kHalfPink = 125;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit caster", {kCarrier, kRedOnly, kRedOnly, kRedOnly, kRedOnly},
                                    200, 100, kHp);
    owner.hp() -= kMissing;
    const auto foe = scenario::make_pet(2, "audit opponent", {kPinkRed, kRedOnly, kRedOnly, kRedOnly, kRedOnly},
                                        100, 100, kHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kPinkRed, kRedOnly, kRedOnly, kRedOnly, kRedOnly},
                                            80, 120, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void check_carrier(const Skills& move) {
    const auto& branches = move.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(move.id == kCarrier && move.type == SkillType::Attribute && move.power == 0 && move.accuracy == 95 &&
              move.must_hit && move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty() &&
              branches.size() == 1 && hit != branches.end() && hit->second.size() == 3,
          "the complete original carrier has all three HIT clauses");
    const auto clause = [&](std::size_t index, int id, std::initializer_list<int> args) {
        const auto& entry = hit->second[index];
        const auto& e = entry.effect;
        const auto& ints = e.args.owned_int_args;
        CHECK(entry.registerState == State::BATTLE_FIRST_SKILL_EFFECT && e.id == id &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  ints.size() == args.size() + 2 && std::equal(args.begin(), args.end(), ints.begin() + 2),
              "retain the audited native clause and exact SQLite payload for " << id);
    };
    clause(0, 191, {4});
    clause(1, 1005, {2});
    clause(2, 1121, {1, 50});
}

void check_probes(const ElfPet& foe) {
    const auto& pink = foe.skills[kPinkSlot];
    check_native(pink, 93, {100, kFullPink});
    CHECK(pink.id == kPinkRed && pink.type == SkillType::Special && pink.power == 140 && pink.accuracy == 95 &&
              pink.must_hit && pink.priority == 0 && pink.maxPP == 5 && pink.carryEffects.empty() &&
              pink.effectBranches().size() == 1,
          "19781 retains its actual guaranteed fixed clause and damaging attack");
    const auto& red = foe.skills[kRedSlot];
    CHECK(red.id == kRedOnly && red.type == SkillType::Physical && red.power == 60 && red.must_hit &&
              red.effectBranches().empty() && red.carryEffects.empty(), "10037 is an unmodified red-only input");
}

void prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_carrier(move);
    check_probes(pet(ctx, kFoe));
    check_probes(ctx.seerRobot[kFoe].elfPets[1]);
    const int pp = move.pp;
    const int cast_round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    CHECK_EQ(pet(ctx, kOwner).hp(), kHp - kMissing, "the 1005 clause has real HP to restore");
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kOwner).skills[0].pp, pp - 1, "26527 spent real PP");
    CHECK_EQ(pet(ctx, kOwner).hp(), kHp, "1005 restored the actual deficit");
    CHECK_EQ(pet(ctx, kFoe).hp(), kHp - kMissing, "1005 dealt equal outgoing pink, not incoming damage");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE;
    }), 1, "26527 produced only the co-carrier's outgoing damage segment");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE) && e.amount == kMissing;
    }), 1, "1005 emitted its own equal-value pink damage");
    CHECK(ctx.rule_center_.has_reflect(kOwner), "191 granted reflect");
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [&](const RuleTicket& t) {
        return t.source_owner == kOwner && t.target == kOwner && t.source_effect_id == 191 &&
               t.category == RuleCategory::IMMUNE && t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
               t.tier == static_cast<int>(ImmunityTier::Modern) && t.register_round == cast_round &&
               t.remaining_rounds == 4 && !ctx.rule_center_.is_expired(t, ctx.roundCount);
    }), "191 granted its original Modern immunity");
}

void probe(auto& battle, int slot, int expected_fixed, const char* label) {
    const auto& ctx = battle.context();
    const int before_hp = pet(ctx, kOwner).hp();
    const int before_pp = pet(ctx, kFoe).skills[slot].pp;
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, Action::Skip);
    submit(battle, kFoe, Action::SelectSkill, slot);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kFoe).skills[slot].pp, before_pp - 1, "the actual attack spent one PP");
    int red = 0, fixed = 0;
    int red_hits = 0, fixed_hits = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            CHECK(e.actor == kFoe && e.target == kOwner && e.amount > 0, "only the real probe dealt damage");
            if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                red += e.amount;
                ++red_hits;
            } else {
                CHECK(e.damage_kind == static_cast<int>(DamageKind::FIXED), "the separate pink segment is fixed");
                fixed += e.amount;
                ++fixed_hits;
            }
        }
    }
    CHECK_EQ(red_hits, 1, "an ordinary red hit landed on the shielded pet");
    CHECK_EQ(fixed_hits, slot == kPinkSlot ? 1 : 0, "only 19781 supplied a fixed segment");
    CHECK_EQ(fixed, expected_fixed, label);
    CHECK_EQ(pet(ctx, kOwner).hp(), before_hp - red - fixed, "tape damage exactly accounts for HP loss");
}

void test_one_shot() {
    Source mother(fixture(), kSeed);
    Source direct(fixture(), kSeed);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the independent same-seed battle cast the full carrier identically");

    // MUT: omit only pink_damage_pipeline_ at this materialization. The first
    // fixed segment in the replay, after a successful red-only round, must fail.
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    parked.matches(replay, "the replay starts at the exact original decision");
    parked.matches(other, "the sibling starts at the same decision");

    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kFoe], 1, "the alternate branch changes the attacker, not the shielded pet");
    CHECK_EQ(other.on_stage[kOwner], root.on_stage[kOwner], "the 1121 owner remains on stage");
    CHECK_EQ(pet(other, kOwner).hp(), kHp, "switching the attacker did not damage the shielded pet");
    parked.matches(root, "the alternate switch did not advance the source");
    parked.matches(replay, "the alternate switch did not advance the replay");
    const Checkpoint switched(other);

    const auto play_matched = [&](int slot, int amount, const char* label) {
        const Checkpoint before_direct(direct.context());
        probe(*fork, slot, amount, label);
        before_direct.matches(direct.context(), "branch action did not advance the direct control");
        parked.matches(root, "branch action did not advance the parked source");
        probe(direct, slot, amount, "independent same-seed continuation has the exact same fixed damage");
        Checkpoint(direct.context()).matches(replay, "same inputs match HP, PP, RNG state, rules, buckets and tape");
        CHECK_EQ(replay.rng().draw_count(), direct.context().rng().draw_count(), "RNG draw counts also match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    };
    play_matched(kRedSlot, 0, "red-only 10037 does not spend the pink reduction");
    play_matched(kPinkSlot, kHalfPink, "1121 first cloned fixed segment after red must be exactly 125");
    switched.matches(other, "spending the replay's charge did not advance the switched sibling");

    const Checkpoint replay_half(replay);
    probe(*sibling, kPinkSlot, kHalfPink, "the switched sibling still owns its separate 125-point reduction");
    replay_half.matches(replay, "the sibling's first hit did not advance the replay");
    replay_half.matches(direct.context(), "the sibling's first hit did not advance the same-seed control");
    const Checkpoint sibling_half(other);
    play_matched(kPinkSlot, kFullPink, "1121's second cloned fixed segment must be the full 250");
    sibling_half.matches(other, "the spent replay did not alter the sibling");

    const Checkpoint replay_spent(replay);
    probe(*sibling, kPinkSlot, kFullPink, "the switched sibling also exhausts its own charge exactly once");
    replay_spent.matches(replay, "the sibling's full hit did not alter the replay");
    parked.matches(root, "both branches left the source parked");
    probe(mother, kPinkSlot, kHalfPink, "the source still owns its charge after both forks consumed theirs");
    replay_spent.matches(replay, "consuming the source's charge did not alter the replay");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_one_shot();
}
