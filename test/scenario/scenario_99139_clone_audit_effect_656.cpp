// Effect 656: real 28165 [656:100,2] samples exactly two distinct roster
// slots, including already-zero and unlimited slots that the zeroing primitive leaves alone.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 28165, kChanceMove = 34251, kBasic = 10037;
using Pp = std::array<int, 5>;
constexpr Pp kInitialPp{5, 7, 0, 9, -1};

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kChanceMove, kBasic, kBasic, kBasic}, 200, 100, 4000);
    auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, 4000);
    auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 4200);
    for (std::size_t i = 0; i < kInitialPp.size(); ++i) {
        foe.skills[i].pp = kInitialPp[i];
        reserve.skills[i].pp = kInitialPp[i];
    }
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const ElfPet& p) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = p.skills[i].pp;
    return result;
}

struct Draws final : ChanceResolver {
    std::vector<ChancePick> picks;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "the observer must not force any PP chance or slot outcome");
        return 0;
    }
    void record_sample(const ChancePoint& p, int outcome) override {
        if (p.kind == ChanceSiteKind::NativeSkill && p.rule_id == 656) picks.push_back({p, outcome});
    }
};

std::size_t play(auto& battle, int slot, bool change_target = false) {
    auto& ctx = battle.context();
    const int target = change_target ? 1 : ctx.on_stage[kFoe];
    const auto& target_pet = ctx.seerRobot[kFoe].elfPets[target];
    const Pp before = pp(target_pet);
    const auto& move = pet(ctx, kOwner).skills[slot];
    const int before_pp = move.pp;
    const int hp = target_pet.hp();
    const auto from = ctx.tape_.samples().size();
    Draws draws;
    ctx.binary_chance_replay.emplace().weighted_resolver = &draws;
    submit(battle, kOwner, Action::SelectSkill, slot);
    submit(battle, kFoe, change_target ? Action::ChoosePet : Action::Skip, change_target ? 1 : 0);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == target && move.pp == before_pp - 1, "the exact full DB carrier spent PP against the actual selected pet");
    CHECK(slot == 0 ? target_pet.hp() == hp : target_pet.hp() < hp,
          "the true attribute and red carriers retain their separate damage behavior");
    const std::size_t gate_count = slot == 0 ? 0 : 1;
    CHECK(draws.picks.size() >= gate_count, "the authentic stochastic carrier declares its own 40-percent gate");
    bool success = true;
    if (gate_count > 0) {
        const auto& [point, value] = draws.picks[0];
        CHECK(point.subsite_id == 0 && point.percent == 40 && (value == 0 || value == 1),
              "the natural gate uses the true unmodified DB probability");
        success = value != 0;
    }
    CHECK_EQ(draws.picks.size(), gate_count + (success ? 2u : 0u), "a successful gate samples exactly two slots, a failed gate samples none");
    auto expected = before;
    std::size_t changed = expected.size();
    std::array<int, 5> slots{0, 1, 2, 3, 4};
    int changes = 0;
    for (std::size_t i = 0; success && i < 2; ++i) {
        const auto& [point, pick] = draws.picks[gate_count + i];
        CHECK(point.subsite_id == 1 && point.range && point.range->low == static_cast<int>(i) &&
                  point.range->high == 4 && pick >= static_cast<int>(i) && pick <= 4,
              "each original contiguous slot draw is observed without forcing or resampling");
        std::swap(slots[i], slots[pick]);
        const auto chosen = static_cast<std::size_t>(slots[i]);
        if (expected[chosen] > 0) {
            ++changes;
            changed = chosen;
            CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
                return e.type == EventType::EVENT_PP_REDUCED && e.target == kFoe && !e.blocked &&
                       e.slot == static_cast<int>(chosen) && e.amount == expected[chosen];
            }), 1, "an actually positive selected slot reports its full original PP debit");
            expected[chosen] = 0;
        }
    }
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_PP_REDUCED && e.target == kFoe;
    }), changes, "selected zero or unlimited targets are not resampled and emit no debit event");
    CHECK(pp(target_pet) == expected, "the observed natural slot picks account for each real finite PP change");
    return changed;
}

std::size_t prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 656, {100, 2});
    check_native(pet(ctx, kOwner).skills[1], 656, {40, 2});
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 95 && !move.must_hit &&
              pet(ctx, kOwner).skills[1].id == kChanceMove,
          "both alternate actual DB carriers retain their genuine registered conditions");
    const auto changed = play(source, 0);
    CHECK(changed < kInitialPp.size() && kInitialPp[changed] > 0, "the fixed seed genuinely selected a positive finite PP slot");
    return changed;
}

void test_zero() {
    Source mother(fixture(), 1235u);
    Source direct(fixture(), 1235u);
    const auto zero_slot = prepare(mother);
    const auto selected = prepare(direct);
    CHECK_EQ(selected, zero_slot, "real same-seed openings zeroed the same actual slot");
    const Pp undrained = kInitialPp;
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the two games reached the same actual sampled PP changes");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(std::size_t(zero_slot) < undrained.size() && undrained[zero_slot] > 0,
          "the specialized clone mutation targets a genuinely selected formerly positive slot");
    CHECK_EQ(pp(pet(replay, kFoe))[zero_slot], 0, "656 clone materialized the original actual sampled finite PP zero");
    parked.matches(replay, "clone contains the genuine random PP loss and RNG cursor");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    play(*sibling, 0, true);
    CHECK(other.on_stage[kFoe] == 1 && pp(other.seerRobot[kFoe].elfPets[0]) == pp(pet(root, kFoe)),
          "only the real switched target is subject to further assigned slot draws");
    parked.matches(root, "only the sibling selected the alternate target");
    parked.matches(replay, "the alternate PP loss did not advance replay");
    const Checkpoint switched(other);
    for (int slot : {1, 0, 1}) {
        const Checkpoint control(direct.context());
        play(*fork, slot);
        control.matches(direct.context(), "replay cannot advance independent direct draws");
        parked.matches(root, "more true draws cannot change the source's parked PP");
        switched.matches(other, "the distinct target and draw outcomes stay independent");
        play(direct, slot);
        Checkpoint(direct.context()).matches(replay, "actual HP, stages, PP, RNG, buckets and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_zero();
}
