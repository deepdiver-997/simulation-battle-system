// Effect 544: full DB carrier 15896 [544] selectively cures the holder's
// original Burn, Poison and Frostbite on a hit. The Burn case also gives it
// live Bleed so a blanket cure cannot pass. All statuses come from DB moves.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using enum EventType;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kCure = 15896, kBasic = 10037, kSpeed = 20017;
constexpr int kPoisonMove = 12100, kFrostMove = 12991, kBurnWard = 22322, kBleedMove = 16386;
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kPoison = static_cast<int>(AbnormalStatusId::Poison);
constexpr int kFrost = static_cast<int>(AbnormalStatusId::Frostbite);
constexpr int kBleed = static_cast<int>(AbnormalStatusId::Bleed);
constexpr int kSpeedLevel = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr int kHp = 6400, kDuration = 2, kBleedDamage = 80;
constexpr std::size_t kCureSlot = 0, kBasicSlot = 1, kSetupSlot = 2;

std::array<SeerRobot, 2> fixture(int status) {
    const int applier = status == kBurn ? kBurnWard : (status == kPoison ? kPoisonMove : kFrostMove);
    const auto owner = scenario::make_pet(1, "audit caster", {kCure, kBasic, kSpeed, kBasic, kBasic}, 200, 110, kHp);
    const auto foe = scenario::make_pet(2, "audit opponent", {applier, kBasic, kBleedMove, kBasic, kBasic}, 100, 90, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

void play(auto& battle, Action owner, int owner_slot, Action foe, int foe_slot) {
    const int round = battle.context().roundCount;
    submit(battle, kOwner, owner, owner_slot);
    submit(battle, kFoe, foe, foe_slot);
    fresh_decision(battle.context());
    CHECK_EQ(battle.context().roundCount, round + 1, "the genuine actions reached the next fresh decision");
}

int anomaly_events(const BattleContext& ctx, std::size_t from, EventType type, int actor, int status) {
    return count_events(ctx, from, [=](const BattleEvent& e) {
        return e.type == type && e.actor == actor && e.target == kOwner && e.amount == status;
    });
}

void check_ward(const Skills& ward) {
    const auto& hit = ward.effectBranches().at(SkillExecResult::HIT);
    const std::array ids{4, 4, 164};
    const std::array payloads{std::array{1, 100, 1}, std::array{3, 100, 1}, std::array{3, 100, kBurn}};
    CHECK(ward.id == kBurnWard && ward.type == SkillType::Attribute && ward.must_hit &&
              ward.pp == 10 && ward.effectBranches().size() == 1 && hit.size() == ids.size() && ward.carryEffects.empty(),
          "22322 retains both buffs and its native Burn-on-damage watcher");
    for (std::size_t i = 0; i < hit.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) &&
                  !e.args.extra && e.args.owned_int_args.size() == 5 &&
                  std::equal(payloads[i].begin(), payloads[i].end(), e.args.owned_int_args.begin() + 2),
              "22322 uses each genuine audited effect with its DB arguments");
    }
}

int prepare(Source& battle, int status) {
    auto& ctx = battle.context();
    const auto& cure = ctx.getPet(kOwner).skills[kCureSlot];
    check_native(cure, 544, {});
    CHECK(cure.id == kCure && cure.type == SkillType::Special && cure.power == 90 && cure.accuracy == 100 &&
              cure.priority == 2 && cure.pp == 20 && !cure.must_hit && cure.effectBranches().size() == 1 &&
              cure.carryEffects.empty(), "15896 is the full single-effect DB carrier, not a synthetic cure");

    const auto& applier = ctx.getPet(kFoe).skills[0];
    if (status == kBurn) {
        // Register the 3-round ward and hit it on its final live round. In that
        // same round 16386 strips 20017's real boost and applies original Bleed.
        check_ward(applier);
        check_native(ctx.getPet(kOwner).skills[kSetupSlot], 4, {kSpeedLevel, 100, 2});
        check_native(ctx.getPet(kFoe).skills[kSetupSlot], 636, {1, kBleed});
        const int start = ctx.roundCount;
        play(battle, Action::SelectSkill, kSetupSlot, Action::SelectSkill, 0);
        CHECK_EQ(applier.pp, 9, "the original 22322 ward spent PP");
        CHECK_EQ(ctx.ability_levels[kOwner][kSpeedLevel], 2, "20017 provided a real boost for the Bleed trigger");
        play(battle, Action::Skip, 0, Action::Skip, 0);
        CHECK_EQ(ctx.roundCount, start + 2, "the ward is in its final live round");
    } else {
        const bool poison = status == kPoison;
        check_native(applier, poison ? 11 : 14, {100});
        CHECK(applier.id == (poison ? kPoisonMove : kFrostMove) && applier.power == (poison ? 15 : 40) &&
                  applier.accuracy == 100 && applier.effectBranches().size() == 1 && applier.carryEffects.empty(),
              "the original guaranteed poison or frostbite move is intact");
    }

    const bool bleed = status == kBurn;
    const auto foe_slot = bleed ? kSetupSlot : 0;
    const int pp = ctx.getPet(kFoe).skills[foe_slot].pp;
    const int round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    CHECK(ctx.abnormal_status_end_round == decltype(ctx.abnormal_status_end_round){},
          "no status is preloaded on either side");
    play(battle, bleed ? Action::SelectSkill : Action::Skip, kBasicSlot, Action::SelectSkill, foe_slot);
    CHECK_EQ(ctx.getPet(kFoe).skills[foe_slot].pp, pp - 1, "the real applying attack spent PP");
    CHECK_EQ(anomaly_events(ctx, from, EVENT_ANOMALY_APPLIED, kFoe, status), 1,
             "the opponent applied exactly one original targeted status");
    CHECK_EQ(anomaly_events(ctx, from, EVENT_ANOMALY_APPLIED, kFoe, kBleed), bleed ? 1 : 0,
             "only the Burn case also received real Bleed from 16386");
    if (bleed) {
        CHECK_EQ(ctx.ability_levels[kOwner][kSpeedLevel], 0, "16386 actually removed the boost to apply Bleed");
        CHECK(ctx.has_active_abnormal_status(kOwner, kBleed), "Bleed is active alongside Burn at the decision");
    }
    const int end = round + kDuration;
    auto timers = decltype(ctx.abnormal_status_end_round){};
    timers[kOwner][status] = end;
    if (bleed) timers[kOwner][kBleed] = end;
    CHECK(ctx.has_active_abnormal_status(kOwner, status) && ctx.abnormal_status_end_round == timers,
          "the original statuses occupy their exact nondefault slots at the pre-cure decision");
    return end;
}

struct Snapshot {
    Checkpoint checkpoint;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(std::declval<const BattleContext&>().rng().draw_count()) draws;

    explicit Snapshot(const BattleContext& ctx)
        : checkpoint(ctx), timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {}

    void matches(const BattleContext& ctx, const char* label) const {
        checkpoint.matches(ctx, label);
        CHECK(ctx.abnormal_status_end_round == timers, label << ": raw status timers differ");
        CHECK_EQ(ctx.rng().draw_count(), draws, label << ": RNG draw count differs");
    }
};

int damage(const BattleContext& ctx, std::size_t from, int actor, int target, DamageKind kind, int amount = 0) {
    int total = 0;
    count_events(ctx, from, [&](const BattleEvent& e) {
        if (e.type != EVENT_TAKE_DAMAGE || e.actor != actor || e.target != target ||
              e.damage_kind != static_cast<int>(kind)) return false;
        if (amount) CHECK_EQ(e.amount, amount, "the status damage event retains its precise amount");
        total += e.amount;
        return true;
    });
    return total;
}

void cure_or_basic(auto& battle, int status, int end, bool cast_cure) {
    auto& ctx = battle.context();
    const bool bleed = status == kBurn;
    const auto slot = cast_cure ? kCureSlot : kBasicSlot;
    const int id = cast_cure ? kCure : kBasic;
    const int hp = ctx.getPet(kOwner).hp(), foe_hp = ctx.getPet(kFoe).hp();
    const int cure_pp = ctx.getPet(kOwner).skills[kCureSlot].pp;
    const int basic_pp = ctx.getPet(kOwner).skills[kBasicSlot].pp;
    const auto from = ctx.tape_.samples().size();
    CHECK_EQ(ctx.roundCount, end - 1, "choose the move before natural expiry");
    CHECK(ctx.has_active_abnormal_status(kOwner, status), "the cure target is live before the selected attack");
    play(battle, Action::SelectSkill, slot, Action::SelectSkill, kBasicSlot);
    CHECK_EQ(ctx.getPet(kOwner).skills[kCureSlot].pp, cure_pp - (cast_cure ? 1 : 0), "only 15896 spends the cure PP");
    CHECK_EQ(ctx.getPet(kOwner).skills[kBasicSlot].pp, basic_pp - (cast_cure ? 0 : 1), "only the sibling spends basic PP");
    CHECK_EQ(count_events(ctx, from, [=](const BattleEvent& e) {
        return e.type == EVENT_SKILL_USED && e.actor == kOwner && e.target == kFoe && e.skill_id == id;
    }), 1, "the selected real attack executed once");
    const int red = damage(ctx, from, kOwner, kFoe, DamageKind::NORMAL);
    CHECK(red > 0 && ctx.getPet(kFoe).hp() == foe_hp - red, "the full attack hit and applied real red damage");
    const int tick = damage(ctx, from, kOwner, kOwner, DamageKind::TRUE_DMG, kHp / 8);
    const int bleed_tick = damage(ctx, from, kOwner, kOwner, DamageKind::FIXED, kBleedDamage);
    CHECK_EQ(tick, kHp / 8, "the listed status already ticks at action start, before the hit-time cure");
    CHECK_EQ(bleed_tick, bleed ? kBleedDamage : 0, "only the simultaneous Bleed ticks in the attack round");
    CHECK_EQ(ctx.getPet(kOwner).hp(), hp - tick - bleed_tick - damage(ctx, from, kFoe, kOwner, DamageKind::NORMAL),
             "actual HP reflects status damage and the foe's reply, not a heal from 544");
    auto expected = decltype(ctx.abnormal_status_end_round){};
    if (!cast_cure) expected[kOwner][status] = end;
    if (bleed) expected[kOwner][kBleed] = end;
    CHECK(ctx.abnormal_status_end_round == expected,
          "544 cleared only the listed slot on hit; the sibling retained its slot and Bleed was untouched");
    CHECK_EQ(anomaly_events(ctx, from, EVENT_ANOMALY_EXPIRED, -1, status), 0,
             "the cleared raw slot cannot be mistaken for natural expiry in the attack round");
}

void followup(auto& battle, int status, int end, bool cast_cure) {
    auto& ctx = battle.context();
    const auto from = ctx.tape_.samples().size();
    CHECK_EQ(ctx.roundCount, end, "the next decision tests natural expiry at the original deadline");
    play(battle, Action::SelectSkill, kBasicSlot, Action::SelectSkill, kBasicSlot);
    CHECK_EQ(anomaly_events(ctx, from, EVENT_ANOMALY_EXPIRED, -1, status), cast_cure ? 0 : 1,
             "only an uncured listed status reaches natural expiry");
    CHECK_EQ(anomaly_events(ctx, from, EVENT_ANOMALY_EXPIRED, -1, kBleed), status == kBurn ? 1 : 0,
             "the real non-list Bleed expires normally even after 544 landed beside it");
    CHECK(ctx.abnormal_status_end_round == decltype(ctx.abnormal_status_end_round){},
          "natural expiry retires exactly the remaining raw slots");
    CHECK_EQ(damage(ctx, from, kOwner, kOwner, DamageKind::TRUE_DMG), 0, "no listed tick after its deadline");
    CHECK_EQ(damage(ctx, from, kOwner, kOwner, DamageKind::FIXED), 0, "no Bleed tick after its deadline");
    CHECK_EQ(static_cast<int>(ctx.ws.skill_power_view[kOwner]), 60, "the real follow-up attack has its ordinary power");
}

void test_clone(int status, unsigned seed) {
    Source mother(fixture(status), seed);
    Source direct(fixture(status), seed);
    const int end = prepare(mother, status);
    CHECK_EQ(prepare(direct, status), end, "independent same-seed play reached the pre-cure decision");
    const auto& root = mother.context();
    const Snapshot parked(root);
    parked.matches(direct.context(), "independent setup agrees before cloning");

    // Clone-only MUT: skip abnormal_status_end_round during this one
    // materialization. The first post-clone check below must fail on the live slot.
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.abnormal_status_end_round[kOwner][status], end,
             "544 materialized clone lost the live pre-cure abnormal_status_end_round");
    parked.matches(replay, "the materialized clone retains exact pre-cure state, RNG and ordered tape");
    const auto state = nlohmann::json::parse(replay.getFullStateJson());
    const auto& visible = state.at("player0").at("party").at(replay.on_stage[kOwner]).at("abnormalStates");
    CHECK_EQ(visible.size(), status == kBurn ? 2u : 1u, "the clone displays exactly the live original statuses");
    for (const auto& entry : visible) {
        const int id = entry.at("id");
        CHECK((id == status || (status == kBurn && id == kBleed)) && entry.at("remaining") == 1,
              "visible status ids and remaining duration agree with the live raw slots");
    }

    auto sibling = mother.clone();
    parked.matches(sibling->context(), "the alternate branch starts at the same status decision");
    cure_or_basic(*sibling, status, end, false);
    followup(*sibling, status, end, false);
    const Snapshot alternate(sibling->context());
    parked.matches(root, "the alternate did not mutate the parked source");
    parked.matches(replay, "the alternate did not advance the cure branch");
    parked.matches(direct.context(), "the alternate did not advance independent direct play");

    const auto step_both = [&](auto step) {
        const Snapshot control(direct.context());
        step(*fork, status, end, true);
        control.matches(direct.context(), "fork input did not mutate direct play");
        parked.matches(root, "fork input left the source's live raw statuses parked");
        alternate.matches(sibling->context(), "fork input left the alternate branch isolated");
        step(direct, status, end, true);
        Snapshot(direct.context()).matches(replay, "same-seed continuation agrees on statuses, RNG, HP, PP and ordered tape");
    };
    step_both([](auto& battle, auto... args) { cure_or_basic(battle, args...); });
    step_both([](auto& battle, auto... args) { followup(battle, args...); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone(kBurn, 42u);
    test_clone(kPoison, 42u);
    test_clone(kFrost, 42u);
}
