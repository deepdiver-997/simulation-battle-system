// 931: full 19668 [931:1]. The native transfer must move a positive target
// stage before choosing a PP slot. Real 20065/20017 supply the positive stages;
// normal skips and a voluntary target switch supply the no-transfer controls.
#include "clone_audit_harness.h"

#include <effects/spirit_lifecycle.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 931, kMove = 19668;
constexpr int kAccuracy = 5, kSpeed = 4, kAccuracyMove = 20065, kSpeedMove = 20017, kBasic = 10037;
constexpr unsigned kSeed = 1235u;
using Pp = std::array<int, 5>;
using Stages = std::array<int, BattleContext::kAbilityLevelSlotCount>;

std::array<SeerRobot, 2> fixture() {
    // Keep first move deterministic even against the real +2 Speed target (effective Speed 200).
    auto own = scenario::make_pet(1, "audit owner", {kMove, kBasic, kBasic, kBasic, kBasic}, 240, 200, 6000);
    own.skills[0] = Skills(kMove);
    // 12-25 包把 19668 基础暴击 0→1/16；定标的掷骰模型按钉零口径统计，暴击是噪声。
    own.skills[0].critical_strike_rate = 0.0f;
    const auto foe = scenario::make_pet(2, "audit target", {kAccuracyMove, kSpeedMove, kBasic, kBasic, kBasic}, 100, 100, 7500);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kAccuracyMove, kSpeedMove, kBasic, kBasic, kBasic}, 100, 100, 7500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own, empty, empty, empty, empty, empty}), SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

Pp pp(const ElfPet& p) {
    Pp result{};
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = p.skills[i].pp;
    return result;
}

Stages stages(const BattleContext& ctx, int side) {
    Stages result{};
    std::ranges::copy(ctx.ability_levels[side], result.begin());
    CHECK(std::ranges::equal(result, ctx.ws.view_levels[side]), "raw and effective stages agree in the unmodified fixture");
    return result;
}

void check_carrier(const Skills& move) {
    const auto& e = check_native(move, kEffect, {1});
    const auto& select = move.selection_effects();
    CHECK((move.id == kMove && move.type == SkillType::Special && move.power == 160 && move.accuracy == 95 &&
           move.must_hit && move.critical_strike_rate == 0 && Skills(kMove).critical_strike_rate == 6.25f &&
           move.priority == 0 && move.maxPP == 5 &&
           move.effectBranches().size() == 1 && move.carryEffects.empty() && select.size() == 1 &&
           select[0].registerState == State::BATTLE_FIRST_MOVE_RIGHT && Skills::is_base_priority_effect(select[0].effect) &&
           e.args.owned_int_args == std::vector{kOwner,kFoe,1} && e.args.vec_count == 0 &&
           move.effectBranches().at(SkillExecResult::HIT)[0].registerState == State::BATTLE_FIRST_SKILL_EFFECT),
          "the complete original 19668, including its base-priority node and only native HIT clause");
}

void turn(auto& game, Action own, Action foe, int foe_slot = 0) {
    const int round = game.context().roundCount;
    submit(game, kOwner, own, 0);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "real actions advance to the next legal decision");
}

void setup_turn(auto& game, int slot, bool use_boost) {
    const auto& ctx = game.context();
    const auto& target = pet(ctx, kFoe);
    auto want = pp(target);
    auto expected = stages(ctx, kFoe);
    const auto own = stages(ctx, kOwner);
    const auto& move = target.skills[slot];
    const int stat = slot == 0 ? kAccuracy : kSpeed, delta = slot == 0 ? 1 : 2;
    check_native(move, 4, {stat,100,delta});
    CHECK(move.id == (slot == 0 ? kAccuracyMove : kSpeedMove) && move.type == SkillType::Attribute && move.must_hit,
          "the selected real attribute skill changes only the intended ability stage");
    const auto rng = cursor(ctx);
    const auto from = ctx.tape_.samples().size();
    if (use_boost) {
        CHECK(want[slot] > 0 && expected[stat] + delta <= 6, "use a selectable real boost with room to increase");
        --want[slot];
        expected[stat] += delta;
    }
    turn(game, Action::Skip, use_boost ? Action::SelectSkill : Action::Skip, slot);
    CHECK(pp(target) == want && stages(ctx, kFoe) == expected && stages(ctx, kOwner) == own && cursor(ctx) == rng,
          "setup spends only the selected skill's PP, changes only its authentic stage and consumes no draw");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kFoe && e.stat_index == stat &&
               e.level_delta == delta && e.level_after == expected[stat];
    }), int(use_boost), "exact positive stage was produced by a real attribute cast, or absent on Skip");
}

struct Draws final : ChanceResolver {
    std::vector<ChancePick> picks;
    std::vector<ChancePick> other;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "the recorder must not determine the PP slot");
        return 0;
    }
    void record_sample(const ChancePoint& p, int outcome) override {
        if (p.kind == ChanceSiteKind::NativeSkill && p.rule_id == kEffect) picks.push_back({p, outcome});
        else other.push_back({p, outcome});
    }
};

struct Hit {
    int raw = 0, red = 0, slot = -1, pre_zero = 0;
    bool operator==(const Hit&) const = default;
};

Hit attack(auto& game, int speed, int accuracy, bool switch_target = false) {
    auto& ctx = game.context();
    const int target_slot = switch_target ? 1 : ctx.on_stage[kFoe];
    const auto& target = ctx.seerRobot[kFoe].elfPets[target_slot];
    const auto& move = pet(ctx, kOwner).skills[0];
    const int own_pp = move.pp, hp = target.hp(), round = ctx.roundCount;
    const auto own = stages(ctx, kOwner);
    Stages target_stages{};
    target_stages[kSpeed] = speed;
    target_stages[kAccuracy] = accuracy;
    CHECK(switch_target ? target_stages == Stages{} : stages(ctx, kFoe) == target_stages,
          "the exact expected target stages, or an untouched incoming reserve, are ready before 19668");
    auto expected_pp = pp(target);
    const auto from = ctx.tape_.samples().size();
    const auto draw_count = ctx.rng().draw_count();
    const int moved = int(speed > 0) + int(accuracy > 0);
    constexpr auto effect_timing = State::BATTLE_FIRST_SKILL_EFFECT;
    constexpr auto red_timing = State::BATTLE_FIRST_ATTACK_DAMAGE;
    Draws draws;
    CHECK(!ctx.binary_chance_replay, "there is no pre-existing chance frame");
    ctx.binary_chance_replay.emplace().weighted_resolver = &draws;
    turn(game, Action::SelectSkill, switch_target ? Action::ChoosePet : Action::Skip, target_slot);
    const auto classified = ctx.binary_chance_replay->classified_draws;
    const auto sampled = ctx.binary_chance_replay->sampled_draws;
    ctx.binary_chance_replay.reset();
    CHECK(draws.other.empty() && classified == draws.picks.size() && sampled == 1,
          "no speed tie, accuracy or crit draw: only the recorded native pick and one sample-only red variance draw");
    CHECK(ctx.on_stage[kFoe] == target_slot && move.pp == own_pp - 1 && !ctx.is_second_mover(kOwner) &&
          ctx.ws.attack_credential[kOwner].must_hit && !ctx.ws.attack_credential[kOwner].force_execute && !ctx.resolvedDamage.isCrit,
          "original must-hit cast against the real target spends PP and is neither forced nor critical");
    CHECK_EQ(draws.picks.size(), std::size_t(moved > 0), "931 samples exactly one slot only after a successful boost transfer");
    CHECK_EQ(ctx.rng().draw_count(), draw_count + 1 + int(moved > 0), "one normal damage variance draw plus only the gated native slot draw");
    Hit hit{ctx.ws.raw_attack_damage[kOwner], hp - target.hp()};
    if (moved > 0) {
        const auto& [point, result] = draws.picks.front();
        CHECK((point.subsite_id == 0 && point.draw == ChanceDraw::LegacyModulo && point.range == ChanceRange{0,4} &&
               point.options.empty() && point.round == round && point.state == effect_timing && point.actor == kOwner &&
               point.target == kFoe && result >= 0 && result < static_cast<int>(expected_pp.size())),
              "the one actual partial-shuffle pick is the original native [0,4] modulo range in SKILL_EFFECT");
        hit.slot = result;
        if (expected_pp[result] > 0) {
            hit.pre_zero = expected_pp[result];
            expected_pp[result] = 0;
        }
    }
    CHECK(pp(target) == expected_pp, "all five target PP slots match the actual native pick; nothing is debited on no-transfer");
    auto expected_own = own;
    for (std::size_t i = 0; i < own.size(); ++i) expected_own[i] += target_stages[i];
    CHECK(stages(ctx, kOwner) == expected_own && stages(ctx, kFoe) == Stages{}, "all stages and views show the exact transfer or its absence");
    CHECK(hit.raw > 0 && hit.red == hit.raw && ctx.resolvedDamage.final == hit.red,
          "actual HP loss is the unamplified normal red result, independent of PP debit emission");
    const auto& landed = ctx.last_landed_hit[kFoe][target_slot];
    CHECK(landed.valid && landed.actor == kOwner && landed.kind == int(DamageKind::NORMAL) && landed.amount == hit.red,
          "real target's landed damage ledger agrees with its HP loss");

    std::vector<std::array<int, 4>> changes, expected_changes;
    for (std::size_t stat = 0; stat < target_stages.size(); ++stat) {
        if (target_stages[stat] == 0) continue;
        expected_changes.push_back({kFoe, int(stat), -target_stages[stat], 0});
        expected_changes.push_back({kOwner, int(stat), target_stages[stat], expected_own[stat]});
    }
    int lost = 0, debit = 0, red = 0, used = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        const auto& s = ctx.tape_.samples()[i];
        for (const auto& e : s.events) {
            if (e.type == EventType::EVENT_STAT_CHANGED) {
                CHECK(s.state == int(effect_timing) && e.state == s.state && e.actor == -1 && lost == 0 && debit == 0,
                      "native stage changes are emitted in transfer order before its summary and PP debit");
                changes.push_back({e.target, e.stat_index, e.level_delta, e.level_after});
            } else if (e.type == EventType::EVENT_STAT_BOOSTS_LOST) {
                CHECK(s.state == int(effect_timing) && e.actor == kOwner && e.target == kFoe &&
                      e.amount == moved && e.stat_loss_kind == 1 && changes == expected_changes && debit == 0,
                      "the native transfer reports exactly the positive slots moved, before any PP loss");
                ++lost;
            } else if (e.type == EventType::EVENT_PP_REDUCED) {
                CHECK(s.state == int(effect_timing) && e.state == s.state && s.hp[kFoe] == hp && lost == 1 &&
                      e.actor == -1 && e.target == kFoe && !e.blocked && e.slot == hit.slot && e.amount == hit.pre_zero,
                      "the observed slot's finite debit is the genuine pre-damage 931 event");
                ++debit;
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE && e.target == kFoe) {
                CHECK(s.state == int(red_timing) && e.state == s.state && e.actor == kOwner &&
                      e.damage_kind == int(DamageKind::NORMAL) && e.amount == hit.red && s.hp[kFoe] == hp - hit.red,
                      "one real, later normal red event matches the target HP change");
                ++red;
            } else if (e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kMove) {
                ++used;
            }
        }
    }
    CHECK(changes == expected_changes && lost == int(moved > 0) && debit == int(hit.pre_zero > 0) && red == 1 && used == 1,
          "tape has the complete ordered transfer/debit evidence, or only the genuine hit in the no-boost control");
    std::cout << "931: r" << round << ", target pet " << target_slot << ", moved " << moved
              << ", native draws " << draws.picks.size() << ", sampled slot " << hit.slot
              << ", PP debited " << hit.pre_zero << ", red " << hit.red << std::endl;
    return hit;
}

struct Exact {
    Checkpoint full;
    nlohmann::json raw;
    explicit Exact(const BattleContext& ctx) : full(ctx) {
        raw["draws"] = ctx.rng().draw_count();
        raw["timers"] = ctx.abnormal_status_end_round;
        for (int side = 0; side < 2; ++side) {
            raw["side"].push_back({ctx.on_stage[side], ctx.ability_levels[side], ctx.ws.view_levels[side],
                                   ctx.round_effect_valid_id[side], ctx.ws.raw_attack_damage[side]});
            for (const auto& p : ctx.seerRobot[side].elfPets) {
                auto slots = nlohmann::json::array();
                for (const auto& skill : p.skills) slots.push_back(skill.pp);
                raw["roster"].push_back({p.hp(), std::move(slots)});
            }
            for (const auto& h : ctx.last_landed_hit[side]) raw["landed"].push_back({h.valid,h.actor,h.amount,h.kind});
        }
    }
    void matches(const BattleContext& ctx, const char* label) const {
        full.matches(ctx, label);
        CHECK(Exact(ctx).raw == raw, label << ": exact roster PP/HP, raw timers, stages/views, epochs, ledgers and draw count");
    }
};

void prep(Source& game, bool boost) {
    check_carrier(pet(game.context(), kOwner).skills[0]);
    CHECK(stages(game.context(), kOwner) == Stages{} && stages(game.context(), kFoe) == Stages{}, "fixture starts with neutral stages");
    setup_turn(game, 0, boost);
    setup_turn(game, 1, boost);
}

void test() {
    Source mother(fixture(), kSeed), straight(fixture(), kSeed), switch_straight(fixture(), kSeed), neutral(fixture(), kSeed);
    prep(mother, true);
    prep(straight, true);
    prep(switch_straight, true);
    prep(neutral, false);
    CHECK(cursor(mother.context()) == cursor(neutral.context()), "both real boosts and their Skip controls enter the attack at the identical RNG cursor");
    const auto& root = mother.context();
    const auto starting_pp = pp(pet(root, kFoe));
    const auto opening = attack(mother, 2, 1);
    CHECK(opening.slot >= 0 && opening.pre_zero > 0 && opening.pre_zero == starting_pp[opening.slot] &&
          opening.pre_zero < pet(root, kFoe).skills[opening.slot].maxPP,
          "the natural opening pick debited a real previously spent but still positive finite slot");
    CHECK(attack(straight, 2, 1) == opening && attack(switch_straight, 2, 1) == opening,
          "independent same-seed genuine openings select the same finite slot, debit and red");
    CHECK_EQ(attack(neutral, 0, 0).slot, -1, "same-seed real hit on the no-boost target never draws for 931 or debits PP");

    const Exact parked(root);
    parked.matches(straight.context(), "independent straight inputs reach the identical post-debit decision");
    parked.matches(switch_straight.context(), "independently played switch control reaches the same legal starting point");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    std::cout << "931: authentic post-transfer PP-zero decision admitted" << std::endl;
    CHECK_EQ(pet(replay, kFoe).skills[opening.slot].pp, 0, "931 clone preserves the exact sampled finite PP zero after actual transfer");
    parked.matches(replay, "clone preserves the exact stage transfer, zeroed PP slot, actual hit and tape");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto reserve_pp = pp(other.seerRobot[kFoe].elfPets[1]);
    const auto from = other.tape_.samples().size();
    const auto switched = attack(*sibling, 0, 0, true);
    CHECK(switched == attack(switch_straight, 0, 0, true), "real switch and hit reproduce on the independently played control");
    Exact(switch_straight.context()).matches(other, "switch branch matches real same-seed straight switch");
    CHECK(other.on_stage[kFoe] == 1 && other.round_effect_valid_id[kFoe] != root.round_effect_valid_id[kFoe] &&
          pp(other.seerRobot[kFoe].elfPets[0]) == pp(pet(root, kFoe)) && pp(pet(other, kFoe)) == reserve_pp && switched.slot == -1,
          "voluntary switch leaves the exact prior PP zero on the benched target and does not debit the unboosted reserve");
    CHECK_EQ(count_events(other, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kFoe && e.switch_cause == int(SwitchCause::ACTIVE);
    }), 1, "the reserve actually entered by a legal voluntary switch");
    parked.matches(root, "switching the sibling cannot change the parked source");
    parked.matches(replay, "switching the sibling cannot change replay's target or exact PP loss");
    const Exact switched_checkpoint(other);

    const auto pair_turn = [&](auto advance, const char* label) {
        const Exact before(straight.context());
        const auto result = advance(*fork);
        before.matches(straight.context(), "clone inputs do not advance the independent straight game");
        CHECK(result == advance(straight), "independent real continuation agrees with the clone's result");
        Exact(straight.context()).matches(replay, label);
        parked.matches(root, "real continuations leave the original transfer and PP debit parked");
        switched_checkpoint.matches(other, "real continuations cannot affect the switched sibling");
    };
    pair_turn([&](auto& game) {
        const auto next = attack(game, 0, 0);
        CHECK(next == switched && pet(game.context(), kFoe).skills[opening.slot].pp == 0,
              "same variance on the original and identically built reserve; the original debited slot remains zero");
        return next;
    }, "real next hit on the now-unboosted original target performs no new PP debit");
    const int still_selectable = opening.slot == 1 ? 0 : 1;
    pair_turn([&](auto& game) { setup_turn(game, still_selectable, true); return 0; },
              "the foe can use its other authentic boost skill despite the copied zero slot");
    pair_turn([&](auto& game) {
        return attack(game, still_selectable == 1 ? 2 : 0, still_selectable == 0 ? 1 : 0);
    }, "a genuine fresh boost reopens the native PP draw on both straight and cloned continuations");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
