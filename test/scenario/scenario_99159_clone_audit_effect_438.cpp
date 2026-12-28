// Effect 438: full 35020 [438:50,3] uses a genuine 50% gate. A win
// restores one third of maximum HP, capped by missing HP; a loss never heals.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 35020, kBasic = 10037, kMax = 3900;
constexpr int kHeal = kMax / 3;

std::array<SeerRobot, 2> fixture(int missing) {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, kMax);
    owner.hp() -= missing;
    const auto reserve = scenario::make_pet(2, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 180, 100, kMax);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Samples final : ChanceResolver {
    std::vector<ChancePick> draws;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "the observer must not force a draw");
        return 0;
    }
    void record_sample(const ChancePoint& point, int result) override {
        if (point.kind == ChanceSiteKind::NativeSkill && point.rule_id == 438) draws.push_back({point, result});
    }
};

struct Use {
    bool won;
    int restored;
    bool operator==(const Use&) const = default;
};

Use attack(auto& battle) {
    auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const int hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    Samples samples;
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK_EQ(samples.draws.size(), 1u, "real carrier hit and sampled its genuine 438 gate exactly once");
    const auto& [point, outcome] = samples.draws.front();
    CHECK(point.actor == kOwner && point.target == kOwner && point.subsite_id == 0 && point.percent == 50 &&
              point.draw == ChanceDraw::LegacyModulo && (outcome == 0 || outcome == 1),
          "the unforced sampled gate is the original 50-percent native site");
    const int restored = outcome ? std::min(kHeal, kMax - hp) : 0;
    CHECK(foe_hp - pet(ctx, kFoe).hp() == ctx.ws.raw_attack_damage[kOwner] && ctx.ws.raw_attack_damage[kOwner] > 0 &&
              move.pp == pp - 1 && pet(ctx, kOwner).hp() == hp + restored,
          "the authentic move lands real red, pays PP, and the sampled outcome gives only the actual permitted heal");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], restored, "the ordinary healing ledger matches actual restored HP");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& ev) {
        return ev.type == EventType::EVENT_HEAL_RESTORED && ev.target == kOwner && ev.amount == restored;
    }), restored > 0 ? 1 : 0, "only a positive actual heal emits the original restoration event");
    return {outcome != 0, restored};
}

int prepare(Source& battle) {
    const auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 438, {50, 3});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 120 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0, "the whole original 35020 keeps natural hit and probability rules");
    const auto result = attack(battle);
    CHECK(result.won && result.restored > 0, "this fixed seed reached a real nondefault successful heal for its clone checkpoint");
    return result.restored;
}

void test_cure() {
    Source capped(fixture(1), 1235u);
    const int one = prepare(capped);
    CHECK_EQ(one, 1, "the same real successful gate caps a one-third heal to one missing HP");
    Source mother(fixture(3200), 1235u);
    Source direct(fixture(3200), 1235u);
    const int actual = prepare(mother);
    const int straight = prepare(direct);
    CHECK(actual == straight && actual == kHeal, "independent live duels reached the actual full one-third recovery");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both original seeded duels reproduce the genuine post-heal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], actual, "438 clone materialized the exact naturally sampled heal amount");
    parked.matches(replay, "the cloned decision retained the actual heal, damage, PP and random cursor");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    const auto alternative = attack(*sibling);
    CHECK(other.on_stage[kOwner] == 1 && alternative.restored == 0 && pet(other, kOwner).hp() == kMax &&
              other.seerRobot[kOwner].elfPets[0].hp() == pet(root, kOwner).hp(),
          "the genuinely switched full-HP recipient cannot heal or alter the benched caster's real HP");
    parked.matches(root, "the alternate recipient did not change the parked original healing result");
    parked.matches(replay, "the alternate action did not advance the other clone's random cursor");
    const Checkpoint switched(other);

    int failures = 0, wins = 0;
    for (int i = 0; i < 3; ++i) {
        const Checkpoint control(direct.context());
        const auto fork_use = attack(*fork);
        failures += !fork_use.won;
        wins += fork_use.won;
        control.matches(direct.context(), "replay cannot advance the independent natural samples");
        parked.matches(root, "later casts cannot change the parked original nondefault recovery");
        switched.matches(other, "the healthy alternate recipient remained independent");
        const auto direct_use = attack(direct);
        CHECK(fork_use == direct_use, "same seed authentic attacks agree on the sampled gate and actual healing");
        Checkpoint(direct.context()).matches(replay, "real PP, HP, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
    CHECK(wins > 0 && failures > 0, "the fixed seed naturally exercises both continuations without forcing chance");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_cure();
}
