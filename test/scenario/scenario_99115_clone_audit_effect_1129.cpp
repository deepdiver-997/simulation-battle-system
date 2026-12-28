// Effect 1129: original 33067 [1129:20,2] doubles the proc chance, not
// the red multiplier, after a real positive stage. Chance observations never force draws.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 33067, kBoost = 20017, kBasic = 10037;
constexpr int kSpeed = 4;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBoost, kMove, kBasic, kBasic}, 200, 100, 6500);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kMove, kBoost, kMove, kBasic, kBasic}, 180, 100, 6500);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Samples final : ChanceResolver {
    std::vector<ChancePick> draws;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "the passive recorder must never choose an outcome");
        return 0;
    }
    void record_sample(const ChancePoint& point, int outcome) override {
        if (point.kind == ChanceSiteKind::NativeSkill && point.rule_id == 1129) draws.push_back({point, outcome});
    }
};

bool attack(auto& battle, int chance, int slot = 0) {
    auto& ctx = battle.context();
    const int hp = pet(ctx, kFoe).hp();
    const auto& move = pet(ctx, kOwner).skills[slot];
    check_native(move, 1129, {20, 2});
    const int pp = move.pp;
    const int round = ctx.roundCount;
    Samples samples;
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    submit(battle, kOwner, Action::SelectSkill, slot);
    submit(battle, kFoe, Action::Skip);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK_EQ(samples.draws.size(), 1u, "the real attack samples 1129 exactly once");
    const auto& [point, outcome] = samples.draws.front();
    CHECK(point.actor == kOwner && point.target == kFoe && point.round == round && point.subsite_id == 0 &&
              point.percent == chance && point.draw == ChanceDraw::LegacyModulo,
          "the real 20% declaration doubles to 40%, not 100%, when boosted");
    CHECK(outcome == 0 || outcome == 1, "the sampled result is a real binary outcome");
    CHECK_EQ(ctx.ws.damage_add_pct[kOwner], 100 * outcome, "a sampled proc adds 100%, never twice the multiplier");
    const int raw = ctx.ws.guard_detect_damage[kFoe];
    CHECK(raw > 0 && move.pp == pp - 1, "the unmodified DB attack landed and paid PP");
    CHECK_EQ(hp - pet(ctx, kFoe).hp(), raw * (1 + outcome), "actual HP loss reflects the sampled ordinary multiplier");
    return outcome != 0;
}

int prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1129, {20, 2});
    check_native(pet(ctx, kOwner).skills[1], 4, {kSpeed, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 150 &&
              move.accuracy == 100 && !move.must_hit && move.priority == 0,
          "the original DB move keeps its normal accuracy and red damage");
    attack(source, 20);
    submit(source, kOwner, Action::SelectSkill, 1);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kSpeed], 2, "real Agility establishes the positive stage without raising Attack");
    for (int tries = 1; tries <= 5; ++tries) {
        if (attack(source, 40)) return tries;
    }
    CHECK(false, "the fixed seed must reach a real boosted success within five tries");
    return 0;
}

void test_multiplier() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int tries = prepare(mother);
    const int direct_tries = prepare(direct);
    CHECK_EQ(direct_tries, tries, "independent play used the exact same naturally sampled prefix");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "same seed reaches the same real boosted 1129 proc");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.damage_add_pct[kOwner], 100, "1129 clone materialized the genuine sampled multiplier in ws");
    parked.matches(replay, "clone retained the actual proc, red damage and RNG cursor");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][kSpeed] == 0,
          "only the alternate owner lost the positive stage by switching");
    attack(*sibling, 20);
    parked.matches(root, "the alternate branch did not erase the parked positive stage or sampled proc");
    parked.matches(replay, "the alternate branch's unboosted sample did not advance replay");
    const Checkpoint switched(other);

    for (int i = 0; i < 3; ++i) {
        // Each slot keeps its real finite PP, including the copy used in preparation.
        const Checkpoint control(direct.context());
        const bool fork_proc = attack(*fork, 40, 2);
        control.matches(direct.context(), "the branch's natural sample did not advance direct play");
        parked.matches(root, "later random draws do not mutate the parked source");
        switched.matches(other, "later boosted attempts do not advance the switched branch");
        const bool direct_proc = attack(direct, 40, 2);
        CHECK_EQ(direct_proc, fork_proc, "the true seeded draws agree in both continuations");
        Checkpoint(direct.context()).matches(replay, "natural results, HP, PP, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_multiplier();
}
