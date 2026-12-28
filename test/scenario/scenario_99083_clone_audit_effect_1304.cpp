// Effect 1304: real 27882 [1304:2,25] modifies the foe's two Defense
// views at ROUND_START for the next two rounds, without altering base stats.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 27882;
constexpr int kPhysical = 10037;
constexpr int kSpecial = 10013;
constexpr auto kDefense = NumericalPropertyIndex::DEFENSE;
constexpr auto kSpecialDefense = NumericalPropertyIndex::SPECIAL_DEFENSE;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kPhysical, kSpecial, kPhysical, kPhysical}, 200, 150, 2500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kPhysical, kPhysical, kPhysical, kPhysical, kPhysical}, 100, 100, 2500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kPhysical, kPhysical, kPhysical, kPhysical, kPhysical}, 90, 100, 2500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* live_tick(const BattleContext& ctx) {
    for (const auto& [key, node] : ctx.skills_effects.at(State::BATTLE_ROUND_START, kOwner)) {
        (void)key;
        if (node.getEffectId() == 1304 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
            node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* node = live_tick(ctx);
    CHECK(node, "1304 clone materialized the live next-round dual-defense node");
    CHECK(node->getRegisteredRound() == start && node->getDurationRounds() == 2 && node->source_id_ == 1304 &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_, "the original next-round timing and scope are unchanged");
    const auto& e = *node->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, 25} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
          "the audited identity carries the exact owned dual-defense reduction payload");
}

void defense(const BattleContext& ctx, int value) {
    CHECK_EQ(ctx.ws.battle_attrs[kFoe][kDefense], value, "the current battle physical Defense view is exact");
    CHECK_EQ(ctx.ws.battle_attrs[kFoe][kSpecialDefense], value, "the current battle special Defense view is exact");
}

EffectFn cast(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 1304, {2, 25}).logic;
    CHECK(move.id == kMove && move.type == SkillType::Attribute && !move.must_hit && move.accuracy == 95,
          "the whole original 27882 DB carrier is used");
    const int start = ctx.roundCount + 1;
    const int pp = move.pp;
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the genuine carrier spent PP");
    defense(ctx, 100);
    check_window(ctx, start, fn);
    return fn;
}

void test_defense() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = cast(mother);
    CHECK(cast(direct) == fn, "the independent real skill opened the same next-round window");
    const auto& root = mother.context();
    const int start = root.roundCount;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the fresh next-round decision agrees with direct play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "the unexecuted next-round tick was retained in an actual fork");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::SelectSkill, 1);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK_EQ(other.on_stage[kFoe], 1, "the alternate branch selected a real reserve target");
    CHECK(pet(other, kFoe).hp() < 2500 && other.seerRobot[kFoe].elfPets[0].hp() == 2500,
          "only the actual reserve took the hit in the switch branch");
    // At a normal decision the selected switch resolves before ROUND_START,
    // so the live tick scales the freshly synced reserve rather than the bench.
    defense(other, 75);
    parked.matches(root, "the switched branch did not change the original battle attrs or target");
    parked.matches(replay, "the switched branch did not change the other fork");
    const Checkpoint switched(other);

    for (const auto [slot, value] : std::array<std::pair<int, int>, 3>{{{1, 75}, {2, 75}, {1, 100}}}) {
        const auto& attack = pet(replay, kOwner).skills[slot];
        CHECK(attack.type == (slot == 1 ? SkillType::Physical : SkillType::Special), "the genuine attack exercises the corresponding defense channel");
        const int pp = attack.pp;
        const int before_hp = pet(replay, kFoe).hp();
        const Checkpoint before(direct.context());
        submit(*fork, kOwner, Action::SelectSkill, slot);
        submit(*fork, kFoe, Action::Skip);
        fresh_decision(replay);
        before.matches(direct.context(), "the replay never advanced its direct comparison");
        parked.matches(root, "the source retained its original untouched Defense view");
        switched.matches(other, "switch outcome in the sibling was isolated");
        submit(direct, kOwner, Action::SelectSkill, slot);
        submit(direct, kFoe, Action::Skip);
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, RNG, buckets and events agree with direct use");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        CHECK(attack.pp == pp - 1 && pet(replay, kFoe).hp() < before_hp, "a real hit consumed the corresponding view");
        defense(replay, value);
    }
    CHECK(!live_tick(replay), "after two next-round red hits the window is inactive");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_defense();
}
