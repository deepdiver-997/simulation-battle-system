// Effect 847: whole 27436 [4,4,847] adds a true high-priority shield.
// A distinct real 49 shield makes consumption order observable after cloning.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 27436, kNormal = 20059, kWeak = 10004, kBasic = 10037, kMixed = 19781, kStrong = 10140;
constexpr int kHigh = 847, kLow = 49, kHighHp = 200, kLowHp = 50;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kNormal, kBasic, kBasic, kBasic}, 200, 100, 4000);
    const auto reserve = scenario::make_pet(2, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 100, 4000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kWeak, kBasic, kMixed, kStrong, kBasic}, 100, 180, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void hit(auto& fight, int slot, bool switching = false) {
    const auto& ctx = fight.context();
    const int target = switching ? 1 : ctx.on_stage[kOwner];
    const auto& victim = ctx.seerRobot[kOwner].elfPets[target];
    const auto& bank = victim.shield_bank_;
    const int hp = victim.hp(), hi = bank.quantity_of(kHigh), lo = bank.quantity_of(kLow), pp = pet(ctx, kFoe).skills[slot].pp;
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, switching ? Action::ChoosePet : Action::Skip, switching ? 1 : 0);
    submit(fight, kFoe, Action::SelectSkill, slot);
    fresh_decision(ctx);
    const int raw = ctx.ws.raw_attack_damage[kFoe];
    CHECK(raw > 0 && ctx.on_stage[kOwner] == target && pet(ctx, kFoe).skills[slot].pp == pp - 1,
          "the actual attack targeted the intended pet and consumed finite PP");
    const int absorbed_hi = std::min(raw, hi), absorbed_lo = std::min(raw - absorbed_hi, lo);
    CHECK_EQ(bank.quantity_of(kHigh), hi - absorbed_hi, "red damage consumes the true 847 source first");
    CHECK_EQ(bank.quantity_of(kLow), lo - absorbed_lo, "the genuine ordinary shield only absorbs spill after 847");
    CHECK_EQ(victim.hp(), hp - raw + absorbed_hi + absorbed_lo - (slot == 2 ? 250 : 0),
             "actual HP preserves ordinary red ordering and fixed damage still bypasses both shield sources");
    const bool broke = (hi > 0 && hi == absorbed_hi) || (lo > 0 && lo == absorbed_lo);
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SHIELD_BROKEN && e.actor == kFoe && e.target == kOwner;
    }), int(broke), "the real attack publishes a shield-break event only when an entry was depleted");
}

int prepare(Source& fight) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 95 && !move.must_hit &&
              move.priority == 0 && move.carryEffects.empty(), "the complete original 27436 is used without changing accuracy");
    const auto& hit_effects = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(hit_effects.size() == 3 && move.effectBranches().size() == 1, "both original ability clauses accompany the shield");
    const auto clause = [&](std::size_t i, int id, std::vector<int> args) {
        const auto& e = hit_effects[i].effect;
        CHECK(e.id == id && EffectFactory::is_clone_audited(e) && !e.args.extra && e.args.owned_int_args == args,
              "the full original native clause retains its exact arguments");
    };
    clause(0, 4, {kOwner, kFoe, 1, 100, 2});
    clause(1, 4, {kOwner, kFoe, 3, 100, 2});
    clause(2, 847, {kOwner, kFoe, kHighHp});
    check_native(pet(ctx, kOwner).skills[1], kLow, {kLowHp});
    check_native(pet(ctx, kFoe).skills[2], 93, {100, 250});
    const auto& bank = pet(ctx, kOwner).shield_bank_;
    submit(fight, kOwner, Action::SelectSkill, 1);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(bank.count() == 1 && bank.quantity_of(kLow) == kLowHp, "actual original 49 installed the ordinary shield before 847");
    const int pp = move.pp;
    submit(fight, kOwner, Action::SelectSkill, 0);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(move.pp == pp - 1 && bank.count() == 2 && bank.quantity_of(kHigh) == kHighHp && bank.quantity_of(kLow) == kLowHp &&
              ctx.ability_levels[kOwner][1] == 2 && ctx.ability_levels[kOwner][3] == 2,
          "the real original cast adds priority shield while both real stat clauses actually land");
    hit(fight, 0);
    const int remaining = bank.quantity_of(kHigh);
    CHECK(remaining > 0 && remaining < kHighHp && bank.quantity_of(kLow) == kLowHp,
          "a true red hit left a nondefault partial 847 next to an untouched original ordinary shield");
    return remaining;
}

void test_banks() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u);
    const int remaining = prepare(mother), same = prepare(direct);
    CHECK_EQ(remaining, same, "genuine independent weak hits agree on the partial high-priority shield");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both real banks reached the same legal partly absorbed decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay, kOwner).shield_bank_.quantity_of(kHigh), remaining, "847 clone materialized the actual partial high-priority shield");
    CHECK_EQ(pet(replay, kOwner).shield_bank_.quantity_of(kLow), kLowHp, "ordinary shield stays separate from the original 847 source");
    parked.matches(replay, "true HP, PP, stat clauses and actual ordered shield state survive");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    hit(*sibling, 1, true);
    CHECK(other.on_stage[kOwner] == 1 && pet(other, kOwner).shield_bank_.empty(), "a real reserve receives red without inheriting either shield");
    parked.matches(root, "switch did not consume the original partial shield");
    parked.matches(replay, "only the alternative branch advanced through the reserve hit");
    const Checkpoint switched(other);
    for (const int slot : {1, 2, 3}) {
        const Checkpoint before(direct.context());
        hit(*fork, slot);
        before.matches(direct.context(), "continuing genuine damage did not advance independent direct play");
        parked.matches(root, "using copied shields did not consume the source bank");
        switched.matches(other, "using copied shields did not advance the alternate target");
        hit(direct, slot);
        Checkpoint(direct.context()).matches(replay, "full exact resulting HP, PP, stages, buckets, RNG and tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw anomaly timers agree");
    }
    CHECK(pet(replay, kOwner).shield_bank_.empty(), "real independent red hits depleted both original sources");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_banks();
}
