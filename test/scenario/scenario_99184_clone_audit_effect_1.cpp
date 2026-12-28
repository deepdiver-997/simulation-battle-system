// Effect 1: whole 10016 [1] heals from the actual red-damage result.
// The original permanent bridge is still present at the next legal choice,
// but its payload is armed only for the real use round.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMaxHp = 5000;
constexpr int kMove = 10016, kBasic = 10037, kQuick = 11043;
constexpr int kSkip = -1;

std::array<SeerRobot, 2> fixture(int opposing_atk = 400) {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 220, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kBasic, kQuick, kBasic, kBasic, kBasic}, 100, opposing_atk, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kQuick, kBasic, kBasic, kBasic}, 90, opposing_atk, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void bridge(const BattleContext& ctx, int armed) {
    for (const auto timing : {State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION}) {
        const auto& bucket = ctx.skills_effects.at(timing, kOwner);
        const auto it = std::find_if(bucket.begin(), bucket.end(), [](const auto& e) { return e.second.getEffectId() == 1; });
        CHECK(it != bucket.end(), "1 clone materialized the genuine physically persistent drain bridge");
        const auto& n = it->second;
        const auto& e = *n.getEffect();
        CHECK(n.getTriggerState() == timing && n.owner() == kOwner && n.source_id_ == 1 && n.getDurationRounds() == -1 &&
                  n.getRegisteredRound() == armed && n.scope_ == EffectScope::ON_STAGE && !n.once_ && !n.isRoundEffect() &&
                  n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount),
              "the original source, lane, epoch and indefinite physical lifetime persist after the armed round");
        CHECK(EffectFactory::is_clone_audited(e) && !e.args.extra && e.args.owned_int_args == std::vector({kOwner, kFoe, armed}),
              "the exact original integer round guard was copied, not normalized to a short window");
    }
}

struct Outcome {
    int own_red, foe_red, restored;
    bool operator==(const Outcome&) const = default;
};

Outcome play(auto& fight, int own, int foe, bool switching = false) {
    const auto& ctx = fight.context();
    const int target = switching ? 1 : ctx.on_stage[kFoe];
    const int hp = pet(ctx, kOwner).hp(), foe_hp = ctx.seerRobot[kFoe].elfPets[target].hp();
    const int pp = own == kSkip ? 0 : pet(ctx, kOwner).skills[own].pp;
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, own == kSkip ? Action::Skip : Action::SelectSkill, own == kSkip ? 0 : own);
    submit(fight, kFoe, switching ? Action::ChoosePet : foe == kSkip ? Action::Skip : Action::SelectSkill,
           switching ? 1 : foe == kSkip ? 0 : foe);
    fresh_decision(ctx);
    Outcome out{};
    int heals = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
                e.damage_kind == static_cast<int>(DamageKind::NORMAL)) out.own_red += e.amount;
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
                e.damage_kind == static_cast<int>(DamageKind::NORMAL)) out.foe_red += e.amount;
            if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) { out.restored += e.amount; ++heals; }
        }
    }
    CHECK(ctx.on_stage[kFoe] == target && (own == kSkip ? out.own_red == 0 : out.own_red > 0) &&
              (foe == kSkip ? out.foe_red == 0 : out.foe_red > 0), "actual red belongs to exactly the selected genuine attack lanes");
    if (own != kSkip) CHECK_EQ(pet(ctx, kOwner).skills[own].pp, pp - 1, "the original attack paid its finite PP");
    const int gap = kMaxHp - hp + (ctx.is_second_mover(kOwner) ? out.foe_red : 0);
    const int expected = own == 0 ? std::min(out.own_red / 2, gap) : 0;
    CHECK_EQ(out.restored, expected, "real drain heal is half the true attributable red, capped by actual missing HP");
    CHECK_EQ(heals, int(expected > 0), "the genuine tape emits at most one actual restoration, not both physical bridges");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], expected, "actual damage-derived restoration distinguishes a fresh cast from a stale node");
    CHECK_EQ(pet(ctx, kOwner).hp(), hp - out.foe_red + expected, "actual owner HP accounts for both directions and drain");
    CHECK_EQ(pet(ctx, kFoe).hp(), foe_hp - out.own_red, "actual foe HP agrees with the red tape");
    return out;
}

Outcome prepare(Source& fight) {
    const auto& move = pet(fight.context(), kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 60 && move.accuracy == 100 && !move.must_hit &&
              move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty(), "use the unchanged full original 10016");
    check_native(move, 1, {});
    play(fight, kSkip, 0);
    const int cast = fight.context().roundCount;
    const auto out = play(fight, 0, kSkip);
    bridge(fight.context(), cast);
    CHECK(out.restored > 0 && fight.context().roundCount == cast + 1, "a real drain already restored HP before the clone decision");
    return out;
}

void test_drain() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), capped(fixture(20), 1234u);
    const auto cap = prepare(capped);
    const auto actual = prepare(mother), same = prepare(direct);
    CHECK(actual == same && actual.restored == actual.own_red / 2 && cap.restored < cap.own_red / 2,
          "genuine prior attacks expose both full-half and missing-HP-capped restoration");
    const auto& root = mother.context();
    const int armed = root.roundCount - 1;
    const Checkpoint parked(root);
    parked.matches(direct.context(), "the complete original attacks agreed before branching");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    bridge(replay, armed);
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], actual.restored, "the genuine already-used heal ledger was retained");
    parked.matches(replay, "both original guarded bridges and the actual healed HP survive materialization");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int old_hp = pet(other, kFoe).hp();
    play(*sibling, 1, kSkip, true);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == old_hp,
          "a real switch directs ordinary red to another target without rearming the old bridge");
    bridge(other, armed);
    parked.matches(root, "the alternate target did not advance the original");
    parked.matches(replay, "the alternate target did not advance the replay");
    const Checkpoint switched(other);
    int active_arm = armed;
    for (const auto [own, foe] : {std::pair{1, 0}, std::pair{0, 1}, std::pair{1, kSkip}}) {
        const Checkpoint before(direct.context());
        if (own == 0) active_arm = replay.roundCount;
        const auto branched = play(*fork, own, foe);
        if (own == 0) CHECK(replay.is_second_mover(kOwner) && branched.restored > 0,
                            "a genuinely faster foe exercises the second AFTER_ACTION drain without crossing red lanes");
        before.matches(direct.context(), "the replay took no input on its independent control");
        parked.matches(root, "normal hits and rearm changed only the advancing battles");
        switched.matches(other, "the alternate target branch remains isolated");
        CHECK(play(direct, own, foe) == branched, "the same independent actions produce the exact damage and heal result");
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, stages, buckets, RNG and tape agree through real rearm");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
        bridge(replay, active_arm);
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_drain();
}
