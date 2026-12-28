// Effect 2533: actual 40007 [2533:100,0,2]. A real Modern ward
// prevents Paralysis and the original fallback restores spent finite PP.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Pp = std::array<int, 5>;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 40007, kWard = 28169, kBasic = 10037, kSpecial = 10295;
constexpr int kParalysis = static_cast<int>(AbnormalStatusId::Paralysis);
constexpr int kPartialSlot = 1, kNearCapSlot = 2;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kSpecial, kBasic, kBasic}, 200, 100, 4500);
    const auto foe = scenario::make_pet(2, "audit fixture", {kWard, kBasic, kBasic, kBasic, kBasic}, 100, 100, 4500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, 4500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

Pp pp(const BattleContext& ctx) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = pet(ctx, kOwner).skills[i].pp;
    return result;
}

bool ward(const BattleContext& ctx) {
    return ctx.is_immune(kFoe, ImmunityType::ANOMALY, State::BATTLE_FIRST_SKILL_EFFECT, kParalysis);
}

void debit(auto& fight, int slot) {
    const auto& ctx = fight.context();
    const int before = pp(ctx)[slot], hp = pet(ctx, kFoe).hp();
    submit(fight, kOwner, Action::SelectSkill, slot);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pp(ctx)[slot] == before - 1 && pet(ctx, kFoe).hp() < hp,
          "the exact original finite slot spent one actual PP on a real landed hit");
}

void arm(auto& fight, bool with_ward) {
    const auto& ctx = fight.context();
    const int before = pet(ctx, kFoe).skills[0].pp;
    submit(fight, kOwner, Action::Skip);
    submit(fight, kFoe, with_ward ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ward(ctx), with_ward, "only full real 28169 installs the eligible count protection");
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, before - int(with_ward), "the genuine ward pays original finite PP");
}

Pp cast(auto& fight, bool blocked, bool switch_target = false) {
    const auto& ctx = fight.context();
    const auto before = pp(ctx);
    const int target = switch_target ? 1 : ctx.on_stage[kFoe];
    const int hp = ctx.seerRobot[kFoe].elfPets[target].hp();
    const auto from = ctx.tape_.samples().size();
    CHECK_EQ(ward(ctx), blocked, "the native payload sees exactly the intended real immunity before acting");
    submit(fight, kOwner, Action::SelectSkill);
    submit(fight, kFoe, switch_target ? Action::ChoosePet : Action::Skip, switch_target ? 1 : 0);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == target && pet(ctx, kFoe).hp() < hp && ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT,
          "the complete original 95%-accurate attack naturally landed against the intended target");
    const auto event = [&](EventType type) {
        return count_events(ctx, from, [&](const BattleEvent& e) {
            return e.type == type && e.actor == kOwner && e.target == kFoe && e.amount == kParalysis;
        });
    };
    CHECK_EQ(event(EventType::EVENT_ANOMALY_APPLIED), int(!blocked), "only the healthy actual target receives Paralysis");
    CHECK_EQ(event(EventType::EVENT_ANOMALY_IMMUNED), int(blocked), "the fallback requires the real 1440 charge to block the application");
    CHECK(!ward(ctx) && ctx.has_active_abnormal_status(kFoe, kParalysis) != blocked,
          "the original ward is consumed, or the fresh target is truly paralyzed");
    auto expected = before;
    if (blocked) {
        for (std::size_t i = 0; i < expected.size(); ++i) {
            expected[i] = std::min(expected[i] + 2, pet(ctx, kOwner).skills[i].maxPP);
        }
    }
    --expected[0];  // The true carrier's normal PP debit follows the HIT effect.
    CHECK(pp(ctx) == expected, "real blocked application restores at most two PP before the carrier's own debit; before="
          << nlohmann::json(before) << " actual=" << nlohmann::json(pp(ctx)) << " expected=" << nlohmann::json(expected));
    return before;
}

Pp prepare(Source& fight, bool blocked) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 120 && move.accuracy == 95 &&
              !move.must_hit && move.priority == 0 && move.pp == 5 && move.carryEffects.empty(),
          "original whole 40007 has no artificially guaranteed hit");
    check_native(move, 2533, {100, kParalysis, 2});
    for (int i = 0; i < 3; ++i) debit(fight, kPartialSlot);
    debit(fight, kNearCapSlot);
    CHECK(pp(ctx)[kPartialSlot] == 17 && pp(ctx)[kNearCapSlot] == 39,
          "genuine uses leave one slot three below cap and one slot one below cap");
    arm(fight, blocked);
    return cast(fight, blocked);
}

void test_restore() {
    Source mother(fixture(), 1235u), direct(fixture(), 1235u), plain(fixture(), 1235u);
    prepare(plain, false);
    const auto before = prepare(mother, true), direct_before = prepare(direct, true);
    const auto& root = mother.context();
    CHECK(before == direct_before && pp(root)[kPartialSlot] == 19 && pp(root)[kNearCapSlot] == 40,
          "real fallback actually restores two to the partial slot and clamps the other at its base cap");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent complete skill reached the same actual capped refund");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pp(replay)[kPartialSlot], before[kPartialSlot] + 2, "2533 copied the actual two PP restored to the partially spent slot");
    parked.matches(replay, "the successful branch retained every actual finite slot and roll");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto switched_before = cast(*sibling, false, true);
    CHECK(other.on_stage[kFoe] == 1 && pp(other)[0] == switched_before[0] - 1,
          "an actual alternate target receives the primary anomaly instead of refunding the skill");
    parked.matches(root, "the alternate target did not change the original PP");
    parked.matches(replay, "the alternate target did not change the replay PP");
    const Checkpoint switched(other);
    const auto paired = [&](auto act) {
        const Checkpoint prior(direct.context());
        act(*fork);
        prior.matches(direct.context(), "replay did not advance independent direct play");
        parked.matches(root, "replay cannot change the original refund");
        switched.matches(other, "replay cannot change the switched sibling's separate result");
        act(direct);
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, stages, buckets, RNG and tape match independent continuation");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    paired([](auto& f) { debit(f, kPartialSlot); });
    paired([](auto& f) { debit(f, kNearCapSlot); });
    paired([](auto& f) { arm(f, true); });
    paired([](auto& f) { cast(f, true); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_restore();
}
