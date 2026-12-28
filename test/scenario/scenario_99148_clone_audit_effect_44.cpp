// Effect 44: full 20567 [44:3] halves real special damage in the existing
// window. Physical attacks ignore it, and expiry restores full special damage.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 20567, kPhysical = 10037, kSpecial = 10013, kDuration = 3;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kPhysical, kPhysical, kPhysical, kPhysical}, 200, 100, 3800);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kPhysical, kPhysical, kPhysical, kPhysical, kPhysical}, 180, 100, 3800);
    const auto foe = scenario::make_pet(3, "audit fixture", {kPhysical, kSpecial, kPhysical, kPhysical, kPhysical}, 100, 180, 3800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* node(const BattleContext& ctx) {
    for (const auto& [key, n] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (n.getEffectId() == 44 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
            n.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &n;
    }
    return nullptr;
}

void check_window(const BattleContext& ctx, int start, EffectFn fn) {
    const auto* n = node(ctx);
    CHECK(n, "44 clone materialized the original live special-reduction priority-time node");
    CHECK(n->getRegisteredRound() == start && n->getDurationRounds() == kDuration && n->source_id_ == 44 &&
              n->scope_ == EffectScope::ON_STAGE && !n->once_, "the original timing, stage scope, source and duration are unchanged");
    const auto& e = *n->getEffect();
    CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, kDuration, 1, 50} &&
               e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5}),
          "the original special-only category and half-damage payload are cloned by value");
}

void hit(auto& battle, Action action, int foe_slot, bool mitigate, int owner_slot = 0) {
    const auto& ctx = battle.context();
    const int target = action == Action::ChoosePet ? owner_slot : ctx.on_stage[kOwner];
    const int hp = ctx.seerRobot[kOwner].elfPets[target].hp();
    const int pp = pet(ctx, kFoe).skills[foe_slot].pp;
    submit(battle, kOwner, action, owner_slot);
    submit(battle, kFoe, Action::SelectSkill, foe_slot);
    fresh_decision(ctx);
    const int raw = ctx.ws.guard_detect_damage[kOwner];
    CHECK(ctx.on_stage[kOwner] == target && raw > 1 && ctx.ws.guard_detect_happened[kOwner] &&
              pet(ctx, kFoe).skills[foe_slot].pp == pp - 1, "the original opposing attack hit the real selected target and spent PP");
    CHECK_EQ(ctx.ws.damage_reduce_mul[kOwner][0], mitigate ? 50 : 0, "only an in-window genuine special attack gets the half-damage slot");
    CHECK_EQ(hp - pet(ctx, kOwner).hp(), mitigate ? raw / 2 : raw, "actual HP matches the exact measured integer mitigation");
}

EffectFn prepare(Source& battle) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto fn = check_native(move, 44, {kDuration}).logic;
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.priority == 0 && move.accuracy == 100 && move.must_hit &&
              pet(ctx, kFoe).skills[0].type == SkillType::Physical && pet(ctx, kFoe).skills[1].type == SkillType::Special,
          "the original 20567 and both real attack categories retain their original DB properties");
    const int pp = move.pp;
    const int start = ctx.roundCount;
    hit(battle, Action::SelectSkill, 1, true);
    CHECK_EQ(move.pp, pp - 1, "the full actual attribute cast paid PP and mitigated the same-round red hit");
    check_window(ctx, start, fn);
    return fn;
}

void test_category() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const auto fn = prepare(mother);
    CHECK(prepare(direct) == fn, "two genuine casts reach the same original live reduction window");
    const auto& root = mother.context();
    const int start = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the real special-only cast agrees with direct play");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay, start, fn);
    parked.matches(replay, "actual cloned decision retains the live native reduction node");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    hit(*sibling, Action::ChoosePet, 1, false, 1);
    CHECK(!node(other) && other.seerRobot[kOwner].elfPets[0].hp() == pet(root, kOwner).hp(),
          "switching the caster cancels only the alternate window, and only the new active pet was hit");
    parked.matches(root, "the sibling's full special hit did not change the parked caster or window");
    parked.matches(replay, "the alternate recipient did not modify replay");
    const Checkpoint switched(other);

    for (const auto [slot, mitigate] : std::array<std::pair<int, bool>, 3>{{{0, false}, {1, true}, {1, false}}}) {
        const Checkpoint control(direct.context());
        hit(*fork, Action::Skip, slot, mitigate);
        control.matches(direct.context(), "the replay did not advance the independent control");
        parked.matches(root, "further damage cannot advance the original live special window");
        switched.matches(other, "the alternate caster remained isolated");
        if (replay.roundCount < start + kDuration) check_window(replay, start, fn);
        else CHECK(!node(replay), "the special-only timed node naturally expires at its original boundary");
        hit(direct, Action::Skip, slot, mitigate);
        Checkpoint(direct.context()).matches(replay, "actual red damage, HP, PP, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_category();
}
