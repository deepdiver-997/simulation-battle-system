// Effect 1131: complete 35623 [1131:150,250,250,350] makes a natural
// fixed-damage range selection; actual Agility switches which range is used.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 35623, kBoost = 20017, kBasic = 10037, kSpeed = 4;
constexpr int kMax = 5500;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBoost, kBasic, kBasic, kBasic}, 200, 100, kMax);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 180, 100, kMax);
    const auto foe = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Samples final : ChanceResolver {
    std::vector<ChancePick> draws;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "the real range sample is never forced");
        return 0;
    }
    void record_sample(const ChancePoint& point, int outcome) override {
        if (point.kind == ChanceSiteKind::NativeSkill && point.rule_id == 1131) draws.push_back({point, outcome});
    }
};

struct Damage {
    int red, pink, hp_before;
    bool operator==(const Damage&) const = default;
};

Damage attack(auto& battle, bool boosted) {
    auto& ctx = battle.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const int pp = move.pp;
    const int hp = pet(ctx, kFoe).hp();
    const auto from = ctx.tape_.samples().size();
    Samples samples;
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK_EQ(samples.draws.size(), 1u, "the whole native skill samples its original fixed range exactly once");
    const auto& [point, roll] = samples.draws.front();
    const int lo = boosted ? 250 : 150;
    const int hi = boosted ? 350 : 250;
    CHECK(point.actor == kOwner && point.target == kFoe && point.subsite_id == 0 && point.range &&
              point.range->low == lo && point.range->high == hi && roll >= lo && roll <= hi,
          "the natural roll uses the exact selected SQLite range and inclusive endpoints");
    int red = 0, pink = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type != EventType::EVENT_TAKE_DAMAGE || e.actor != kOwner || e.target != kFoe) continue;
            if (e.damage_kind == static_cast<int>(DamageKind::FIXED)) pink += e.amount;
            else if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += e.amount;
        }
    }
    CHECK(red > 0 && pink == roll && pet(ctx, kFoe).hp() == hp - red - pink && move.pp == pp - 1,
          "real fixed damage equals the observed natural roll, separate from actual red hit and PP");
    return {red, pink, hp};
}

Damage prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1131, {150, 250, 250, 350});
    check_native(pet(ctx, kOwner).skills[1], 4, {kSpeed, 100, 2});
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.accuracy == 95 && !move.must_hit,
          "the complete original damaging carrier retains its natural hit rules");
    attack(source, false);
    submit(source, kOwner, Action::SelectSkill, 1);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kOwner][kSpeed], 2, "genuine Agility established a boost without increasing Attack");
    return attack(source, true);
}

void test_ranges() {
    Source mother(fixture(), 1235u);
    Source direct(fixture(), 1235u);
    const auto boosted = prepare(mother);
    const auto straight = prepare(direct);
    CHECK(boosted == straight && boosted.pink > 0, "independent games produce the same true nondefault fixed hit");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both real games reached the same boosted range result");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(boosted.hp_before - boosted.red - pet(replay, kFoe).hp(), boosted.pink,
             "1131 clone materialized the exact additional sampled fixed HP debit");
    parked.matches(replay, "the branch retained the original fixed hit, stages, RNG and tape");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][kSpeed] == 0,
          "the separately switched same-move user lost the stage only in its own branch");
    attack(*sibling, false);
    parked.matches(root, "the unboosted alternate hit cannot erase the source's boosted fixed draw");
    parked.matches(replay, "the unboosted alternate hit did not advance the replay");
    const Checkpoint switched(other);

    for (int i = 0; i < 2; ++i) {
        const Checkpoint control(direct.context());
        const auto sample = attack(*fork, true);
        control.matches(direct.context(), "the fork cannot advance the independently played natural samples");
        parked.matches(root, "new draws do not change the parked fixed result");
        switched.matches(other, "the alternate range stayed independent");
        const auto sampled_direct = attack(direct, true);
        CHECK(sample == sampled_direct, "real same-seed continuations agree on the exact ranges and sampled damage");
        Checkpoint(direct.context()).matches(replay, "real continuation HP, PP, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_ranges();
}
