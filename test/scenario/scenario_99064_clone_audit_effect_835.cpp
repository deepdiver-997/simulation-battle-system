// Effect 835: move 18087 has sole [835]. The attack settles with the old
// stage, then its AFTER_ACTION bridge reverses real drops and restores HP.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 18087;
constexpr int kGrowl = 20002;
constexpr int kAgility = 20017;
constexpr int kBasic = 10037;
constexpr int kMax = 1800;
constexpr int kStartHp = 700;
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAgility, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() = kStartHp;
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 150, 100, kMax);
    const auto foe = scenario::make_pet(3, "audit fixture", {kGrowl, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

int hp(const BattleContext& ctx) { return ctx.seerRobot[kOwner].elfPets[ctx.on_stage[kOwner]].hp(); }

void check_reversed(const BattleContext& ctx) {
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], 1, "835 clone retained the authoritative reversed Attack stage");
    CHECK_EQ(ctx.ws.view_levels[kOwner][kAttack], 1, "the view follows the reversed stage");
    CHECK_EQ(ctx.ability_levels[kOwner][kSpeed], 2, "the preexisting positive Speed stage is unaffected");
}

int heals(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner;
    });
}

void prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = ctx.getPet(kOwner).skills[0];
    const auto logic = check_native(move, 835, {}).logic;
    CHECK(move.id == kMove && move.must_hit, "use the real attack carrier unchanged");
    check_native(ctx.getPet(kFoe).skills[0], 5, {kAttack, 100, -1});
    check_native(ctx.getPet(kOwner).skills[1], 4, {kSpeed, 100, 2});
    submit(source, kOwner, Action::SelectSkill, 1);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kAttack], -1, "real Growl supplied a negative authoritative stage");
    const int arm_round = ctx.roundCount;
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the carrier actually spent PP");
    check_reversed(ctx);
    CHECK_EQ(hp(ctx), kMax, "a successful reversal healed to max HP");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], kMax - kStartHp, "the original actual-heal ledger is not nominal max HP");
    CHECK_EQ(heals(ctx, from), 1, "one actual heal follows the reversal");
    bool red = false;
    int flipped = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
                e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red = true;
            if (e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == kAttack) {
                CHECK(red && e.level_delta == 2 && e.level_after == 1, "the stage reversal happens after real red damage");
                ++flipped;
            }
        }
    }
    CHECK_EQ(flipped, 1, "exactly one negative stage was reversed");
    for (auto timing : {State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION}) {
        const auto& nodes = ctx.skills_effects.at(timing, kOwner);
        CHECK(std::ranges::any_of(nodes, [&](const auto& entry) {
            const auto& node = entry.second;
            const auto& effect = *node.getEffect();
            return node.getEffectId() == 835 && node.source_id_ == 835 && node.getRegisteredRound() == arm_round &&
                   node.getDurationRounds() == -1 && effect.logic == logic && EffectFactory::is_clone_audited(effect);
        }), "the original age-guarded AFTER_ACTION node still has its audited identity");
    }
}

void test_reversal() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "the independent battle reached the same reversal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_reversed(replay);
    parked.matches(replay, "the fork retains the reversed stage and original age-guarded nodes");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(sibling->context());
    CHECK_EQ(sibling->context().ability_levels[kOwner][kAttack], 0, "switching resets only the sibling's stage");
    parked.matches(ctx, "switching in the sibling did not change the mother");
    parked.matches(replay, "switching in the sibling did not change the replay fork");
    const Checkpoint switched(sibling->context());
    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "a fork input did not advance the independent battle");
        parked.matches(ctx, "the original post-reversal decision stays parked");
        switched.matches(sibling->context(), "the switched sibling stays independent");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same seed and inputs replay the same real states");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "real raw timers agree");
    };
    auto from = replay.tape_.samples().size();
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    CHECK(hp(replay) < kMax && heals(replay, from) == 0, "the retained nodes did not heal again in a later round");
    const int wounded = hp(replay);
    from = replay.tape_.samples().size();
    both(kOwner, Action::SelectSkill);
    both(kFoe, Action::Skip);
    fresh_decision(replay);
    check_reversed(replay);
    CHECK(hp(replay) == wounded && heals(replay, from) == 0, "a real cast without negative stages did not heal");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_reversal();
}
