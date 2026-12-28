// Effect 1156: a nonlethal use of the original 38365 [1156] arms a team-scoped
// once death watcher. Its delayed HP/PP restoration must survive a decision clone.
#include "clone_audit_harness.h"

#include <effects/spirit_lifecycle.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kCarrier = 38365, kBasic = 10037, kOther = 10108;
constexpr int kCastSlot = 0, kAttackSlot = 1, kMaxHp = 1000;
constexpr int kLeadHp = 500, kWoundedHp = 375, kReserveHp = 250;
constexpr auto kDepleted = std::array{3, 7, 0, -1, 0};
constexpr auto kRestored = std::array{10, 20, 10, -1, 0};

std::array<SeerRobot, 2> fixture() {
    auto lead = scenario::make_pet(1, "audit lead", {kCarrier, kBasic, kOther, kOther, kOther}, 200, 400, kMaxHp);
    auto reserve = scenario::make_pet(2, "audit reserve", {kOther, kBasic, kOther, kOther, kOther}, 190, 400, kMaxHp);
    const auto set_deficits = [](ElfPet& p, int hp, int slot0_pp) {
        p.hp() = hp;
        p.skills[0].pp = slot0_pp;
        p.skills[1].pp = 7;
        p.skills[2].pp = 0;  // Exhausted finite slot must refill too.
        p.skills[3].pp = -1; // Unlimited PP sentinel (positive maxPP distinguishes it from a refill).
        p.skills[4] = Skills(Skills::EmptyPetTag{}); // Empty slot must stay empty.
    };
    set_deficits(lead, kWoundedHp, 4);
    set_deficits(reserve, kReserveHp, 3);
    const auto foe = scenario::make_pet(3, "audit foe", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 100, kLeadHp);
    const auto replacement = scenario::make_pet(4, "audit replacement", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 100, 1);
    const auto last = scenario::make_pet(5, "audit last", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 100, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({lead, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, replacement, last, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

std::array<int, 5> pp(const ElfPet& p) {
    return {p.skills[0].pp, p.skills[1].pp, p.skills[2].pp, p.skills[3].pp, p.skills[4].pp};
}

int check_armed(const BattleContext& ctx, int round) {
    const auto& watchers = ctx.event_center_.watchers();
    CHECK(watchers.size() == 1 && ctx.event_center_.watch_count(EventType::EVENT_DEATH) == 1,
          "1156 alone armed a single death watcher");
    const auto& [id, w] = *watchers.begin();
    CHECK(w.type == EventType::EVENT_DEATH && w.owner == kOwner && w.register_round == round &&
              w.duration_rounds == 0 && w.once && w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 &&
              w.source_effect_id == 0 && w.clone_copyable && w.fn && *w.fn,
          "1156 is the original permanent-until-delivery, once, team watcher with the clone tag only");
    return id;
}

int prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[kCastSlot];
    const auto& raw = move.rawEffectRecords();
    const auto& effect = check_native(move, 1156, {});
    CHECK((move.id == kCarrier && move.type == SkillType::Special && move.power == 130 && move.accuracy == 95 &&
           move.maxPP == 10 && raw.size() == 1 && raw.front().effect_id == 1156 && raw.front().args.empty() &&
           effect.args.owned_int_args == std::vector{kOwner, kFoe}), "the full unmodified DB carrier 38365 [1156]");
    const auto& finisher = pet(ctx, kOwner).skills[kAttackSlot];
    CHECK(finisher.id == kBasic && finisher.rawEffectRecords().empty(), "the genuine finisher has no effect clauses");
    CHECK(ctx.event_center_.watchers().empty(), "no death watcher before using the carrier");
    const auto from = ctx.tape_.samples().size();
    const int cast_round = ctx.roundCount;
    submit(source, kOwner, Action::SelectSkill, kCastSlot);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == cast_round + 1 && pet(ctx, kFoe).hp() > 0 && pet(ctx, kFoe).hp() < kLeadHp &&
              count_events(ctx, from, [](const auto& e) { return e.type == EventType::EVENT_DEATH; }) == 0,
          "the real carrier hit but both pets survived into the following round");
    CHECK(pet(ctx, kOwner).hp() == kWoundedHp && pp(pet(ctx, kOwner)) == kDepleted,
          "the nonlethal cast spent PP without restoring HP or any depleted slot");
    return check_armed(ctx, cast_round);
}

void knock_out(auto& battle) {
    // The finisher has no effect clauses: only the earlier 38365 can restore.
    submit(battle, kOwner, Action::SelectSkill, kAttackSlot);
    submit(battle, kFoe, Action::Skip);
}

void check_knockout(const BattleContext& ctx, int slot) {
    CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.on_stage[kFoe] == slot &&
              pet(ctx, kFoe).hp() == 0 && ctx.pet_death_notified[kFoe][slot], "real KO reached the replacement decision");
}

void check_death_event(const BattleContext& ctx, int slot, std::size_t from) {
    CHECK_EQ(count_events(ctx, from, [=](const auto& e) {
                 return e.type == EventType::EVENT_DEATH && e.actor == kOwner && e.target == kFoe &&
                        e.slot == slot && e.cause == static_cast<int>(DefeatCause::DAMAGE);
             }), 1, "exactly one damage death was delivered for that opposing pet");
}

void check_restore(const BattleContext& ctx, int old_hp, std::size_t from) {
    check_knockout(ctx, 0);
    // HP before any tape/watcher equality: the event_center_ mutant must fail on the actual effect.
    CHECK_EQ(pet(ctx, kOwner).hp(), kMaxHp, "1156 restores the wounded active pet to full HP on the opposing KO");
    CHECK(pp(pet(ctx, kOwner)) == kRestored && pet(ctx, kOwner).skills[3].maxPP == 10 &&
              pet(ctx, kOwner).skills[4].id == -1 && pet(ctx, kOwner).skills[4].maxPP == 0,
          "1156 refills three finite PP slots but preserves the unlimited and empty sentinels");
    check_death_event(ctx, 0, from);
    CHECK_EQ(count_events(ctx, from, [=](const auto& e) {
                 return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == kMaxHp - old_hp;
             }), 1, "one actual restoration for the entire HP deficit");
    CHECK(ctx.event_center_.watchers().empty(), "the once watcher was removed on delivery");
}

void test_restore() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    const int watcher = prepare(mother);
    CHECK_EQ(prepare(direct), watcher, "independent casting produced the same watcher identity");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent same-seed play reached the same armed decision");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    const auto& other = sibling->context();
    parked.matches(other, "the sibling copied the original armed decision");
    CHECK(pet(replay, kOwner).hp() == kWoundedHp && pp(pet(replay, kOwner)) == kDepleted,
          "the replay is still wounded with depleted PP before the finisher");

    const auto from = root.tape_.samples().size();
    knock_out(direct);
    check_restore(direct.context(), kWoundedHp, from);
    knock_out(*fork);
    check_restore(replay, kWoundedHp, from);
    Checkpoint(direct.context()).matches(replay, "the copied callback and direct play agree through the first KO");
    parked.matches(root, "delivery and restoration did not touch the source");
    parked.matches(other, "delivery and restoration did not consume the sibling's watcher");

    const Checkpoint first_ko(replay);
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.watcher_valid_id[kOwner] != root.watcher_valid_id[kOwner] &&
              pet(other, kOwner).hp() == kReserveHp && pp(pet(other, kOwner)) == kDepleted,
          "the sibling voluntarily switched to a separately depleted pet without a restore");
    CHECK_EQ(check_armed(other, root.roundCount - 1), watcher, "the same TEAM watcher survives its owner's switch");
    const auto other_from = other.tape_.samples().size();
    knock_out(*sibling);
    check_restore(other, kReserveHp, other_from);
    CHECK(other.seerRobot[kOwner].elfPets[0].hp() == kWoundedHp && pp(other.seerRobot[kOwner].elfPets[0]) == kDepleted,
          "the team-scoped callback restored the active reserve, not the original caster on the bench");
    first_ko.matches(replay, "the sibling's alternate recipient did not change the first continuation");
    parked.matches(root, "the sibling also left the source unchanged and armed");
    const Checkpoint sibling_ko(other);

    const auto verify_second_ko = [&](auto& battle, const BattleContext& ctx) {
        submit(battle, kFoe, Action::ChoosePet, 1);
        fresh_decision(ctx);
        submit(battle, kOwner, Action::Skip);
        submit(battle, kFoe, Action::SelectSkill);
        fresh_decision(ctx);
        const int wounded = pet(ctx, kOwner).hp();
        CHECK(wounded > 0 && wounded < kMaxHp, "the next opposing pet dealt real damage before the second KO");
        const auto since = ctx.tape_.samples().size();
        knock_out(battle);
        check_knockout(ctx, 1);
        check_death_event(ctx, 1, since);
        auto paid = kRestored;
        --paid[kAttackSlot];
        CHECK(pet(ctx, kOwner).hp() == wounded && pp(pet(ctx, kOwner)) == paid && ctx.event_center_.watchers().empty() &&
                  count_events(ctx, since, [](const auto& e) { return e.type == EventType::EVENT_HEAL_RESTORED; }) == 0,
              "without another cast, the second real opposing KO cannot restore HP or the finisher's spent PP");
    };
    verify_second_ko(*fork, replay);
    first_ko.matches(direct.context(), "replay did not advance the independently played battle");
    verify_second_ko(direct, direct.context());
    Checkpoint(direct.context()).matches(replay, "direct play and replay also agree after the once watcher was spent");
    CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree after both deaths");
    sibling_ko.matches(other, "the second KO did not advance the sibling");
    parked.matches(root, "all continuations left the original wounded, depleted, and armed");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_restore();
}
