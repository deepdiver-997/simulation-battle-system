// 1439: real 35376 [1439:100] checks the target's actual negative stages.
// Real Growl lowers Attack without changing the target's physical defense.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 35376, kGrowl = 20002, kBasic = 10037;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit owner", {kMove, kGrowl, kBasic, kBasic, kBasic}, 200, 150, 5000);
    const auto foe = scenario::make_pet(2, "audit target", {kGrowl, kBasic, kBasic, kBasic, kBasic}, 120, 150, 6500);
    const auto reserve = scenario::make_pet(3, "audit target reserve", {kGrowl, kBasic, kBasic, kBasic, kBasic}, 120, 150, 6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    check_native(move, 1439, {100});
    const auto& selection = move.selection_effects();
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 140 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && move.maxPP == 5 && move.critical_strike_rate == 0.0f &&
              move.carryEffects.empty() && move.effectBranches().size() == 1 && selection.size() == 1 &&
              Skills::is_base_priority_effect(selection.front().effect),
          "complete 35376 keeps its damage type, natural accuracy, base priority and finite PP");
}

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game, kOwner, own, own_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "actual legal inputs advance one decision");
}

void growl(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[1];
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    check_native(move, 5, {0,100,-1});
    CHECK(move.id == kGrowl && !move.must_hit && move.accuracy == 100, "Growl keeps its actual accuracy draw");
    turn(game, Action::SelectSkill, 1, Action::Skip);
    CHECK(move.pp == pp - 1 && ctx.rng().draw_count() == draws + 1 && ctx.ability_levels[kFoe][0] == -1,
          "real Growl spent PP and naturally inflicted a genuine Attack drop");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == 0 && e.level_delta == -1;
    }), 1, "the skill emitted exactly the enabling negative stage");
}

void lane(auto& game, bool swap) {
    const auto& ctx = game.context();
    const auto rng = cursor(ctx);
    turn(game, Action::Skip, 0, swap ? Action::ChoosePet : Action::Skip, 1);
    CHECK(cursor(ctx) == rng && ctx.on_stage[kFoe] == int(swap) && ctx.ability_levels[kFoe][0] == (swap ? 0 : -1),
          "a real target swap clears the stage without spending RNG, unlike the idle lane");
}

struct Hit {
    int accuracy, raw, landed;
    bool operator==(const Hit&) const = default;
};

Hit attack(auto& game, int slot, int amp) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[slot];
    const int hp = pet(ctx, kFoe).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int accuracy = move.must_hit ? -1 : witness.next() % 100;
    CHECK(accuracy < move.accuracy, "the unforced seed naturally hits through the original accuracy gate");
    const int variance = 217 + witness.next() % 39;
    turn(game, Action::SelectSkill, slot, Action::Skip);
    CHECK(move.pp == pp - 1 && ctx.rng().state() == witness.state() && ctx.rng().draw_count() == witness.draw_count() &&
              !ctx.crit_happened[kOwner], "real hit spends finite PP and only natural accuracy/variance draws, never crit");
    const Hit hit{accuracy, ctx.ws.raw_attack_damage[kOwner], hp - pet(ctx, kFoe).hp()};
    const auto& damage = ctx.resolvedDamage;
    CHECK(ctx.ws.damage_add_pct[kOwner] == static_cast<float>(amp) && ctx.ws.damage_add_flat[kOwner] == 0 &&
              damage.addPct == amp, "1439 sets only the additive amplification used by this genuine attack");
    CHECK(hit.raw > 0 && hit.landed == hit.raw * (100 + amp) / 100 && damage.final == hit.landed,
          "actual target HP reconciles exactly with the pre-amplification red and the native modifier");
    const auto& landed = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
    CHECK(landed.valid && landed.actor == kOwner && landed.kind == int(DamageKind::NORMAL) && landed.amount == hit.landed,
          "native landed-hit ledger contains the actual amplified damage");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == hit.landed;
    }), 1, "the real damage event carries the exact same landed amount");
    std::cout << "1439: skill=" << move.id << " slot=" << ctx.on_stage[kFoe] << " accuracy=" << accuracy
              << " variance=" << variance << " addPct=" << amp << " raw=" << hit.raw << " red=" << hit.landed << std::endl;
    return hit;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx), timers(ctx.abnormal_status_end_round), rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx, const char* desc) const {
        base.matches(ctx, desc);
        CHECK(ctx.abnormal_status_end_round == timers && cursor(ctx) == rng, desc << ": actual raw timers and RNG draw count");
    }
};

void test() {
    Source mother(fixture(), kSeed), direct(fixture(), kSeed), neutral(fixture(), kSeed);
    for (Source* game : {&mother, &direct, &neutral}) {
        check_carrier(game->context());
        growl(*game);
        lane(*game, game == &neutral);
    }
    const auto boosted = attack(mother, 0, 100);
    CHECK(boosted == attack(direct, 0, 100), "independent same-seed play really amplifies the same original attack");
    const auto plain = attack(neutral, 0, 0);
    CHECK(boosted.accuracy == plain.accuracy && boosted.raw == plain.raw && boosted.landed == 2 * plain.landed &&
              cursor(mother.context()) == cursor(neutral.context()), "the same natural hit and same defense differ only by the actual target drop");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "independent play matches the true post-amplification decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.damage_add_pct[kOwner], 100.0f, "1439 clone preserves the actual nonzero additive amplification");
    CHECK_EQ(replay.last_landed_hit[kFoe][0].amount, boosted.landed, "actual amplified red is present before replay input");
    parked.matches(replay, "admitted branch preserves actual stat gate, damage, PP, tape and cursor");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    lane(*sibling, true);
    lane(*fork, false);
    parked.matches(root, "distinct real decisions leave the source parked");
    parked.matches(direct.context(), "distinct clone inputs leave independent play parked");
    lane(direct, false);
    Exact(direct.context()).matches(replay, "idle continuation preserves the target drop but clears the prior red modifier");
    CHECK_EQ(replay.ws.damage_add_pct[kOwner], 0.0f, "the finished-round modifier is not a lasting buff");
    const auto switched = attack(*sibling, 0, 0);
    const auto switched_exact = Exact(other);
    const auto paired = [&](int slot, int amp) {
        const Exact before(direct.context());
        const auto result = attack(*fork, slot, amp);
        before.matches(direct.context(), "replay action cannot advance independent straight play");
        CHECK(result == attack(direct, slot, amp), "matching real actions give equal damage and RNG draws");
        Exact(direct.context()).matches(replay, "paired exact continuation");
        parked.matches(root, "replay continuation cannot change the source");
        switched_exact.matches(other, "replay continuation cannot change the actual swapped replacement");
        return result;
    };
    const auto repeated = paired(0, 100);
    CHECK(repeated.accuracy == switched.accuracy && repeated.raw == switched.raw && repeated.landed == 2 * switched.landed &&
              cursor(replay) == cursor(other), "actual alternate target at identical rolls suppresses the copied gate");
    CHECK(paired(2, 0).landed > 0 && replay.ability_levels[kFoe][0] == -1,
          "the authentic different ordinary move remains unamplified even with the negative stage");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
