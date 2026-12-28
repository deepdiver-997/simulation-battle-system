// 837: authentic full 19404 [837:100,100,300]. The original helper stores
// the bonus (not the total drain) in ElfPet::on_stage_storage[8370], and the
// voluntary switch clears it. The original direct debit is not a pink event.
#include "clone_audit_harness.h"

#include <effects/spirit_lifecycle.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kFront = 0;
constexpr int kEffect = 837, kKey = 8370, kMove = 19404, kBasic = 10037;
constexpr int kBase = 100, kGrowth = 100, kCap = 300, kMaxHp = 4000;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit owner", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 140, kMaxHp);
    const auto reserve = scenario::make_pet(2, "audit reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 180, 140, kMaxHp);
    const auto foe = scenario::make_pet(3, "audit foe", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 950, 7000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}), SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

std::optional<int> bonus(const ElfPet& p) {
    const auto it = p.on_stage_storage.find(kKey);
    if (it == p.on_stage_storage.end()) {
        CHECK(p.on_stage_storage.empty(), "no unrelated on-stage keys");
        return std::nullopt;
    }
    const auto* value = storage_cast<int>(&it->second);
    CHECK(p.on_stage_storage.size() == 1 && value && (*value == kGrowth || *value == kCap - kBase),
          "real key 8370 is a nonzero typed int ramp bonus, not a soul mark, battle key, or opaque object");
    return *value;
}

// The shared Checkpoint excludes nonempty pet storage; use 906's per-pet
// snapshot pattern and distinguish an absent key from a numeric value.
struct Snapshot {
    nlohmann::json state;
    StateTape tape;
    explicit Snapshot(const BattleContext& ctx) : state(nlohmann::json::parse(ctx.getFullStateJson())), tape(ctx.tape_) {
        state.erase("uuid");
        state["testDecision"] = {int(ctx.currentState), ctx.roundCount, ctx.operation_collected,
                                  ctx.current_player_id_, int(ctx.first_submitted_side), ctx.need_input(), ctx.finish_flag};
        state["testRng"] = {ctx.rng().state(), ctx.rng().draw_count()};
        state["testTimers"] = ctx.abnormal_status_end_round;
        CHECK(ctx.plugin_storage.empty(), "837 has no battle storage");
        for (int side = 0; side < 2; ++side) {
            state["testStages"].push_back(ctx.ability_levels[side]);
            state["testViews"].push_back(ctx.ws.view_levels[side]);
            for (int slot = 0; slot < 6; ++slot) {
                const auto& p = ctx.seerRobot[side].elfPets[slot];
                CHECK(p.soulmark_storage.empty(), "837 does not write soulmark_storage");
                const auto value = bonus(p);
                CHECK(!value || (side == kOwner && slot == kFront), "only the actual 19404 pet can hold the bonus");
                state["testPetKeys"].push_back({side, slot, kKey, value ? nlohmann::json(*value) : nlohmann::json(nullptr)});
            }
        }
        for (const auto* bucket : {&ctx.skills_effects, &ctx.soul_mark_effects, &ctx.suit_effects,
                                  &ctx.passive_effects, &ctx.updater_effects}) {
            auto entries = nlohmann::json::array();
            for (const auto& [timing, sides] : bucket->all()) {
                for (int side = 0; side < 2; ++side) {
                    for (const auto& [key, node] : sides[side]) {
                        const auto& e = *node.getEffect();
                        entries.push_back({int(timing), side, key, e.id, node.owner(), node.source_id_, node.valid_id_,
                                           node.once_, int(node.scope_), node.getRegisteredRound(), node.getDurationRounds(),
                                           e.args.owned_int_args});
                    }
                }
            }
            std::sort(entries.begin(), entries.end());
            state["testBuckets"].push_back({bucket->active_round_count(0), bucket->active_round_count(1), std::move(entries)});
        }
        CHECK(!tape.overflowed(), "exact tape is complete");
    }
    void matches(const BattleContext& ctx, const char* label) const {
        const Snapshot observed(ctx);
        CHECK(observed.state == state, label << ": " << nlohmann::json::diff(state, observed.state).dump());
        CHECK(observed.tape.samples() == tape.samples() && observed.tape.next_seq() == tape.next_seq(), label << ": exact tape differs");
    }
};

void check_carrier(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& e = check_native(move, kEffect, {kBase, kGrowth, kCap});
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto& select = move.selection_effects();
    CHECK((move.id == kMove && move.type == SkillType::Physical && move.power == 85 && move.accuracy == 100 &&
           !move.must_hit && move.priority == 3 && move.maxPP == 20 && move.pp == 20 && move.critical_strike_rate == 0.0f &&
           move.effectBranches().size() == 1 && move.carryEffects.empty() && hit[0].registerState == State::BATTLE_FIRST_SKILL_EFFECT &&
           e.args.owned_int_args == std::vector{kOwner,kFoe,kBase,kGrowth,kCap} && e.args.vec_count == 0 &&
           select.size() == 1 && select[0].registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
           Skills::is_base_priority_effect(select[0].effect) && select[0].effect.args.owned_int_args == std::vector{kOwner,kFoe,3}),
          "whole DB-backed 19404: natural 100 accuracy, not must-hit, native +3 and unmodified 837 clause");
}

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot = 0) {
    const int round = game.context().roundCount;
    submit(game, kOwner, own, own_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "legal real inputs complete one round");
}

const StateSample& sample(const BattleContext& ctx, std::size_t from, int round, State timing) {
    const auto& samples = ctx.tape_.samples();
    const auto it = std::find_if(samples.begin() + from, samples.end(), [&](const auto& s) {
        return s.round == round && s.state == int(timing);
    });
    CHECK(it != samples.end(), "the tape recorded real handler " << int(timing));
    return *it;
}

struct Hit {
    int direct;
    int red;
    int heal;
    bool operator==(const Hit&) const = default;
};

Hit cast(auto& game, int amount) {
    const auto& ctx = game.context();
    const auto& owner = pet(ctx, kOwner);
    const auto& foe = pet(ctx, kFoe);
    const int round = ctx.roundCount, owner_hp = owner.hp(), foe_hp = foe.hp(), pp = owner.skills[0].pp;
    const int foe_pp = foe.skills[0].pp;
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    CHECK(ctx.on_stage[kOwner] == kFront && owner.skills[0].id == kMove && foe_hp > kCap,
          "test uses the authentic ramp pet against a target that can pay the full drain");
    turn(game, Action::SelectSkill, 0, Action::Skip);
    CHECK(owner.skills[0].pp == pp - 1 && foe.skills[0].pp == foe_pp && !ctx.is_second_mover(kOwner) &&
          ctx.ws.preemptive_level[kOwner] == 3 && !ctx.ws.attack_credential[kOwner].must_hit && !ctx.ws.attack_credential[kOwner].force_execute,
          "native +3 and finite PP were realized without forcing an accuracy hit");
    CHECK_EQ(ctx.rng().draw_count(), draws + 2, "legacy natural 100 accuracy still draws once, followed by one red variance draw");
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kMove;
    }), 1, "real 19404 executed once");
    constexpr State effect_at = State::BATTLE_FIRST_SKILL_EFFECT;
    constexpr State red_at = State::BATTLE_FIRST_ATTACK_DAMAGE;
    const auto& effects = sample(ctx, from, round, effect_at);
    const auto& attack = sample(ctx, from, round, red_at);
    int red = 0, red_count = 0, healed = 0, heals = 0;
    const auto& tape = ctx.tape_.samples();
    for (std::size_t i = from; i < tape.size(); ++i) {
        for (const auto& e : tape[i].events) {
            CHECK(e.type != EventType::EVENT_TAKE_PINK_DAMAGE, "original direct HP write never emits a pink-damage event");
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.target == kFoe) {
                CHECK(e.actor == kOwner && e.damage_kind == int(DamageKind::NORMAL) && e.state == int(red_at) &&
                      tape[i].seq == attack.seq && e.amount > 0, "only the distinct genuine red attack reports damage");
                red += e.amount;
                ++red_count;
            }
            if (e.type == EventType::EVENT_HEAL_RESTORED) {
                CHECK(e.target == kOwner && e.actor == -1 && e.state == int(effect_at) && tape[i].seq == effects.seq && e.amount > 0,
                      "actual heal, when nonzero, is emitted from SKILL_EFFECT before red damage");
                healed += e.amount;
                ++heals;
            }
        }
    }
    CHECK(red_count == 1 && red > 0 && ctx.ws.raw_attack_damage[kOwner] == red && effects.seq < attack.seq,
          "exact red damage is accounted for by the real event and ledger, separately from the drain");
    const int direct = foe_hp - foe.hp() - red;
    CHECK_EQ(direct, amount, "837 HP loss minus genuine red equals the expected growing direct drain");
    CHECK(effects.hp[kFoe] == foe_hp - amount && attack.hp[kFoe] == effects.hp[kFoe] - red,
          "direct debit precedes the ordinary damage handler and has no extra damage event");
    const int want = std::min(amount, kMaxHp - owner_hp);
    CHECK(owner.hp() == owner_hp + want && effects.hp[kOwner] == owner.hp() && effects.max_hp[kOwner] == kMaxHp &&
          healed == want && heals == int(want > 0), "actual healed HP and heal event clamp to the owner's real missing HP");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], want, "healing ledger exposes only actual restoration");
    CHECK(bonus(owner) == std::min(amount - kBase + kGrowth, kCap - kBase),
          "the original typed bonus increments after use and stays at +200 when the amount reaches 300");
    std::cout << "837: r" << round << " direct " << direct << ", red " << red << ", healed " << healed
              << ", HP " << owner_hp << " -> " << owner.hp() << ", typed bonus " << *bonus(owner) << std::endl;
    return {direct, red, healed};
}

Hit prepare(Source& game) {
    const auto& ctx = game.context();
    check_carrier(ctx);
    CHECK(!bonus(pet(ctx, kOwner)) && pet(ctx, kOwner).hp() == kMaxHp, "the fixture starts unarmed and healthy");
    const auto from = ctx.tape_.samples().size();
    const int pp = pet(ctx, kFoe).skills[0].pp;
    turn(game, Action::Skip, 0, Action::SelectSkill);
    const int missing = kMaxHp - pet(ctx, kOwner).hp();
    CHECK(missing > 300 && missing < 600 && pet(ctx, kFoe).skills[0].pp == pp - 1 && !bonus(pet(ctx, kOwner)),
          "the genuine opposing basic attack leaves headroom for 100 and 200 heals, then a clamped 300");
    CHECK_EQ(count_events(ctx, from, [=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == missing;
    }), 1, "missing HP comes only from the real prep attack");
    const auto hit = cast(game, kBase);
    CHECK(bonus(pet(ctx, kOwner)) == kGrowth && hit.heal == kBase, "first cast both actually heals and stores the real nondefault +100");
    return hit;
}

void switch_owner(auto& game, int slot) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const int foe_hp = pet(ctx, kFoe).hp(), epoch = ctx.round_effect_valid_id[kOwner];
    const auto& original = ctx.seerRobot[kOwner].elfPets[kFront];
    const int hp = original.hp(), pp = original.skills[0].pp;
    turn(game, Action::ChoosePet, slot, Action::Skip);
    CHECK(ctx.on_stage[kOwner] == slot && ctx.round_effect_valid_id[kOwner] != epoch && !bonus(original) &&
          original.hp() == hp && original.skills[0].pp == pp && pet(ctx, kFoe).hp() == foe_hp,
          "the real voluntary switch clears the old pet key, doesn't reset HP/PP, and never drains");
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kOwner && e.target == kFoe &&
               e.switch_cause == int(SwitchCause::ACTIVE);
    }), 1, "the switch was a real voluntary stage entry, not a storage edit or death replacement");
}

void test() {
    Source mother(fixture(), kSeed), straight(fixture(), kSeed), switch_straight(fixture(), kSeed);
    const auto first = prepare(mother);
    CHECK(prepare(straight) == first && prepare(switch_straight) == first, "independent same-seed openings gave the same actual drain, red and heal");
    const auto& root = mother.context();
    const Snapshot parked(root);
    parked.matches(straight.context(), "separate straight play agrees at the genuine nonzero first-hit decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(bonus(pet(replay, kOwner)) == kGrowth, "admitted clone owns the genuine nonzero typed 8370 slot");
    parked.matches(replay, "same first drain, exact typed per-pet state, HP/PP, views, timers, RNG, buckets and tape");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    for (int slot : {1, 0}) {
        switch_owner(*sibling, slot);
        switch_owner(switch_straight, slot);
        Snapshot(switch_straight.context()).matches(other, "independent straight switch follows the same actual storage lifecycle");
        parked.matches(root, "voluntary sibling swap did not clear the actual source bonus");
        parked.matches(replay, "voluntary sibling swap did not clear replay's copied bonus");
    }
    const auto sibling_recast = cast(*sibling, kBase);
    CHECK(cast(switch_straight, kBase) == sibling_recast && sibling_recast.heal == kBase,
          "returning owner independently restarts with a full 100 drain and heal");
    Snapshot(switch_straight.context()).matches(other, "cloned and independent voluntary-switch paths match after recasting");
    const Snapshot switched(other);
    parked.matches(replay, "sibling recast did not change replay's genuine first-hit state");

    std::cout << "837: genuine pet-local bonus admitted" << std::endl;
    for (int amount : {200, 300, 300}) {
        const Snapshot before(straight.context());
        const auto result = cast(*fork, amount);
        before.matches(straight.context(), "replay actions cannot advance independent direct play");
        CHECK(cast(straight, amount) == result, "real replay and straight play agree after each subsequent hit");
        Snapshot(straight.context()).matches(replay, "exact ramp, HP, PP, views, raw timers, RNG and tape after actual continuation");
        parked.matches(root, "real continuation never increments the source key or changes its HP/tape");
        switched.matches(other, "real continuation never advances the sibling's restarted ramp");
        if (amount == 200) CHECK_EQ(result.heal, 200, "second use has the full 200 heal");
        else if (result.heal > 0) CHECK(result.heal < kCap && pet(replay, kOwner).hp() == kMaxHp, "third use still debits 300 but clamps healing at max HP");
    }
    CHECK(pet(replay, kOwner).hp() == kMaxHp && replay.ws.last_heal_amount[kOwner] == 0 && bonus(pet(replay, kOwner)) == kCap - kBase,
          "last fully capped 300 drain has zero actual healing at full HP and still retains the capped bonus");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
