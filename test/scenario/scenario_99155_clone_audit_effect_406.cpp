// Effect 406: full DB carriers 22637 [5,100,150] and 24465 [3,100,100].
// Real red hits exercise the typed end/guard slots and the original value-only TEAM
// listener. A different carrier refreshes the end, not the first listener's amount.
#include "clone_audit_stored_checkpoint.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kLong = 22637, kShort = 24465, kRed = 10037;
constexpr int kLongSlot = 0, kShortSlot = 1, kRedSlot = 2, kReserve = 1;
constexpr int kEnd = 99400020, kGuard = 99400022;
constexpr int kLongHeal = 150, kShortHeal = 100;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const std::array<int, 5> moves{kLong, kShort, kRed, kRed, kRed};
    const auto owner = scenario::make_pet(1, "audit fixture", moves, 200, 160, 5000);
    const auto reserve = scenario::make_pet(2, "audit fixture", moves, 80, 160, 5000);
    const auto foe = scenario::make_pet(3, "audit fixture", {kRed, kRed, kRed, kRed, kRed}, 100, 500, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void stored(const BattleContext& ctx, int end) {
    CHECK(ctx.plugin_storage.size() == 2 && battle_int_slot(ctx, kEnd) == end && battle_int_slot(ctx, kGuard) == 1,
          "406 clone materialized the exact typed end round and guard from the real cast");
}

void watcher(const BattleContext& ctx, int id, int cast_round) {
    const auto& watchers = ctx.event_center_.watchers();
    const auto it = watchers.find(id);
    CHECK(watchers.size() == 1 && ctx.event_center_.watch_count(EventType::EVENT_TAKE_DAMAGE) == 1 && it != watchers.end(),
          "the original 406 listener stays unique and keeps its handle across switch, refresh and expiry");
    const auto& w = it->second;
    CHECK(w.type == EventType::EVENT_TAKE_DAMAGE && w.owner == kOwner && w.register_round == cast_round &&
              w.duration_rounds == 0 && !w.once && w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 &&
              w.source_effect_id == 0 && w.fn && w.clone_copyable,
          "406 retains the existing persistent TEAM flags; only the value-only callback is now audited");
}

void play(auto& fight, Action own, int slot, bool incoming, int restored,
          const char* heal_check = "406 live watcher emitted exactly the expected actual restoration") {
    const auto& ctx = fight.context();
    const int round = ctx.roundCount;
    const auto begin = ctx.tape_.samples().size();
    const auto& old_pet = pet(ctx, kOwner);
    const int old_hp = old_pet.hp();
    const bool switching = own == Action::ChoosePet, using_move = own == Action::SelectSkill;
    const auto& target = switching ? ctx.seerRobot[kOwner].elfPets[slot] : old_pet;
    const int hp = target.hp(), foe_hp = pet(ctx, kFoe).hp();
    const auto& own_move = old_pet.skills[using_move ? slot : kRedSlot];
    const auto& foe_move = pet(ctx, kFoe).skills[0];
    const int own_pp = own_move.pp, foe_pp = foe_move.pp;

    submit(fight, kOwner, own, slot);
    submit(fight, kFoe, incoming ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "a real FSM decision advanced one round");
    CHECK(own_move.pp == own_pp - using_move && foe_move.pp == foe_pp - incoming, "real selected moves spent PP");
    if (using_move) {
        CHECK(ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT, "the full DB-backed move took its real HIT path");
        CHECK_EQ(count_events(ctx, begin, [&](const BattleEvent& e) {
            return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == own_move.id;
        }), 1, "the tape contains the actual DB skill use");
    }
    if (switching) {
        CHECK(ctx.on_stage[kOwner] == slot && old_pet.hp() == old_hp, "only the new active pet can take damage or restore HP");
        CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kOwner;
        }), 1, "the reserve actually entered through the FSM");
    }

    const int red = incoming ? ctx.ws.raw_attack_damage[kFoe] : 0;
    const int outgoing = using_move && own_move.id == kRed ? ctx.ws.raw_attack_damage[kOwner] : 0;
    CHECK(!incoming || (red > kLongHeal && red < hp), "actual incoming red damage leaves headroom for both uncapped heal amounts");
    CHECK(!(using_move && own_move.id == kRed) || outgoing > 0, "the owner's actual red hit is a nonzero opposing-lane control");
    int hits = 0;
    int heals = 0;
    count_events(ctx, begin, [&](const BattleEvent& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE) {
            CHECK(e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                      ((incoming && e.actor == kFoe && e.target == kOwner && e.amount == red) ||
                       (outgoing > 0 && e.actor == kOwner && e.target == kFoe && e.amount == outgoing)),
                  "all damage is from the expected actual red hit");
            ++hits;
        } else if (e.type == EventType::EVENT_HEAL_RESTORED) {
            CHECK(hits == 1 && incoming && e.target == kOwner && restored > 0 && e.amount == restored, heal_check);
            ++heals;
        }
        return false;
    });
    CHECK_EQ(hits, incoming + (outgoing > 0), "exactly the selected live red hits landed");
    CHECK_EQ(heals, restored > 0 ? 1 : 0, heal_check);
    CHECK(pet(ctx, kOwner).hp() == hp - red + restored && pet(ctx, kFoe).hp() == foe_hp - outgoing,
          "actual HP on both sides reconciles the real red damage and uncapped restoration");
}

void carriers(const BattleContext& ctx) {
    for (int i : {0, kReserve}) {
        const auto& slots = ctx.seerRobot[kOwner].elfPets[i].skills;
        check_native(slots[kLongSlot], 406, {5, 100, kLongHeal});
        check_native(slots[kShortSlot], 406, {3, 100, kShortHeal});
        for (int slot : {kLongSlot, kShortSlot}) {
            const auto& move = slots[slot];
            const bool longer = slot == kLongSlot;
            CHECK(move.id == (longer ? kLong : kShort) && move.type == SkillType::Attribute && move.power == 0 &&
                      move.accuracy == 100 && move.must_hit && move.priority == 0 &&
                      move.maxPP == (longer ? 5 : 10) && move.pp == move.maxPP,
                  "both whole 406 carriers retain their original move flags and PP");
        }
    }
}

int prepare(Source& fight) {
    const auto& ctx = fight.context();
    carriers(ctx);
    CHECK(ctx.plugin_storage.empty() && ctx.event_center_.watchers().empty(), "no listener or storage existed before using 406");
    const int cast_round = ctx.roundCount;
    play(fight, Action::SelectSkill, kLongSlot, true, kLongHeal);
    stored(ctx, cast_round + 5);
    return cast_round;
}

void test_window() {
    Source mother(fixture(), kSeed), direct(fixture(), kSeed);
    const int cast_round = prepare(mother), original_end = cast_round + 5;
    CHECK_EQ(prepare(direct), cast_round, "direct play started its actual window in the same round");
    const auto& root = mother.context();
    CHECK_EQ(root.event_center_.watchers().size(), 1u, "the real cast registered one watcher");
    const int id = root.event_center_.watchers().begin()->first;
    watcher(root, id, cast_round);
    watcher(direct.context(), id, cast_round);
    const StoredCheckpoint parked(root);
    parked.matches(direct.context(), "independent full casts produced the same live decision");

    // Storage MUT: skip only plugin_storage while materializing this decision.
    // Watcher MUT: after this succeeds, remove only the original handle from fork.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    stored(replay, original_end);
    parked.matches(replay, "the clone starts at the actual active window");
    auto sibling = mother.clone();
    const auto& other = sibling->context();

    play(*fork, Action::Skip, 0, true, kLongHeal, "406 cloned TEAM watcher restored 150 after real incoming red damage");
    watcher(replay, id, cast_round);
    parked.matches(root, "the first cloned trigger did not advance the source");
    parked.matches(other, "the first cloned trigger did not advance its sibling");
    parked.matches(direct.context(), "the first cloned trigger did not advance direct play");
    play(direct, Action::Skip, 0, true, kLongHeal);
    const StoredCheckpoint after_first(replay);
    after_first.matches(direct.context(), "the cloned live restoration matches direct play");

    play(*sibling, Action::ChoosePet, kReserve, true, kLongHeal);
    while (other.roundCount <= original_end) {
        play(*sibling, Action::Skip, 0, true, other.roundCount < original_end ? kLongHeal : 0);
    }
    stored(other, original_end);
    watcher(other, id, cast_round);
    parked.matches(root, "the alternate reserve's hits and unrefreshed expiry did not advance the source");
    after_first.matches(replay, "advancing the sibling past expiry did not affect the live replay window");
    after_first.matches(direct.context(), "the sibling did not advance independent direct play");
    const StoredCheckpoint expired(other);

    const auto matched = [&](Action action, int slot, bool incoming, int restored, int end) {
        const StoredCheckpoint control(direct.context());
        play(*fork, action, slot, incoming, restored);
        control.matches(direct.context(), "replay did not advance independent direct play");
        parked.matches(root, "replay did not consume or refresh the source's window");
        expired.matches(other, "replay did not change the alternate expired window or its reserve");
        play(direct, action, slot, incoming, restored);
        stored(replay, end);
        watcher(replay, id, cast_round);
        watcher(direct.context(), id, cast_round);
        StoredCheckpoint(direct.context()).matches(replay, "HP, PP, typed storage, buckets, RNG and delivered tape agree");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    };
    matched(Action::SelectSkill, kRedSlot, false, 0, original_end);
    matched(Action::ChoosePet, kReserve, true, kLongHeal, original_end);
    CHECK_EQ(replay.roundCount, original_end - 1, "refresh is cast just before the original expiry");
    // The slower reserve casts second: InRounds adds one before the new three-round duration.
    const int refreshed_end = replay.roundCount + 1 + 3;
    matched(Action::SelectSkill, kShortSlot, true, kLongHeal, refreshed_end);
    CHECK_EQ(replay.roundCount, original_end, "the following hits are outside the first expiry but inside the refresh");
    while (replay.roundCount <= refreshed_end) {
        matched(Action::Skip, 0, true, replay.roundCount < refreshed_end ? kLongHeal : 0, refreshed_end);
    }
}

void test_short_first() {
    Source fresh(fixture(), kSeed);
    const auto& ctx = fresh.context();
    carriers(ctx);
    play(fresh, Action::ChoosePet, kReserve, false, 0);
    const int cast_round = ctx.roundCount;
    play(fresh, Action::SelectSkill, kShortSlot, true, 0);  // The slower caster registers after this hit.
    stored(ctx, cast_round + 1 + 3);
    play(fresh, Action::Skip, 0, true, kShortHeal);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
    test_short_first();
}
