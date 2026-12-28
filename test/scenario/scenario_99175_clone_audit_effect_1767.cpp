// 1767: full 37124, raw DB [1767]:[0] (zero-argument native clause).
// Watch the real FSM before damage, after damage, and after restore. Fork only
// after the actual red hit, when the temporary view is restored and the typed
// saved positive level is still present. Expired restore nodes are not active.
#include "clone_audit_stored_checkpoint.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kEffect = 1767, kMove = 37124, kBasic = 10037;
constexpr int kBoost = 20052, kDrop = 20051, kGrowl = 20002, kSelfDef = 20432;
constexpr int kDefense = static_cast<int>(NumericalPropertyIndex::DEFENSE);
constexpr int kAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kSavedBase = 99400040, kSavedDefense = kSavedBase + kOwner * 8 + kDefense, kMask = 99400046 + kOwner;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture(bool second = false) {
    const auto owner = scenario::make_pet(1, "audit owner", {kMove, kBasic, kDrop, kGrowl, kSelfDef}, second ? 60 : 200, 200, 4000);
    const auto foe = scenario::make_pet(2, "audit target", {kBoost, kBasic, kBasic, kBasic, kBasic}, 100, 100, 4000);
    const auto reserve = scenario::make_pet(3, "audit reserve", {kBoost, kBasic, kBasic, kBasic, kBasic}, 80, 100, 4000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}), SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

const ContinuousEffect* record(const BattleContext& ctx, State timing) {
    const auto& nodes = ctx.skills_effects.at(timing, kOwner);
    const auto key = (static_cast<std::uint64_t>(kEffect) << 32) | kEffect;
    const auto found = nodes.find(key);
    return found == nodes.end() ? nullptr : &found->second;
}

void check_records(const BattleContext& ctx, int cast, bool expired) {
    const auto fn = pet(ctx, kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect.logic;
    for (State timing : {kFirst, kSecond}) {
        const auto* n = record(ctx, timing);
        CHECK(n && n->getTriggerState() == timing && n->owner() == kOwner && n->source_id_ == kEffect &&
              n->getRegisteredRound() == cast && n->getDurationRounds() == 1 && n->scope_ == EffectScope::ON_STAGE &&
              n->valid_id_ == ctx.round_effect_valid_id[kOwner] && n->isRoundEffect() && !n->once_ &&
              n->isExpired(ctx.roundCount) == expired, "both physical restore records preserve their one-round lifetime, epoch and scope");
        const auto& e = *n->getEffect();
        CHECK((e.logic == fn && EffectFactory::is_clone_audited(e) && e.left_round == 1 && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner} && e.args.owned_vec_offsets == std::vector{0} &&
               e.args.owned_vec_sizes == std::vector{1} && e.args.int_args == e.args.owned_int_args.data() &&
               e.args.vec_offsets == e.args.owned_vec_offsets.data() && e.args.vec_sizes == e.args.owned_vec_sizes.data()),
              "the original owned [owner] restore uses the tagged, audited cast identity");
    }
}

void check_saved(const BattleContext& ctx, int level) {
    CHECK(battle_int_slot(ctx, kSavedDefense) == level, "1767 retained the exact nonzero typed saved Defense slot");
    CHECK(battle_int_slot(ctx, kMask) == 0 && !battle_int_slot(ctx, kSavedBase + kAttack) && ctx.plugin_storage.size() == 2,
          "restore clears the pending mask but retains the saved Defense; the negative Attack was never saved");
}

void check_view(const BattleContext& ctx, int defense, int view, int foe_attack = -1) {
    CHECK(ctx.ability_levels[kFoe][kDefense] == defense && ctx.ws.view_levels[kFoe][kDefense] == view &&
          ctx.ability_levels[kFoe][kAttack] == foe_attack && ctx.ws.view_levels[kFoe][kAttack] == foe_attack,
          "authoritative stages stay put, and only the positive opposing Defense view may differ");
    for (int i = 0; i < kSampleLevelSlots; ++i) {
        CHECK(ctx.ws.view_levels[kOwner][i] == ctx.ability_levels[kOwner][i] &&
              (i == kDefense || ctx.ws.view_levels[kFoe][i] == ctx.ability_levels[kFoe][i]),
              "own views and all non-Defense opposing slots were untouched");
    }
}

void both(auto& game, Action owner, int owner_slot, Action foe, int foe_slot = 0) {
    const int round = game.context().roundCount;
    submit(game, kOwner, owner, owner_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "actual selections advanced one round");
}

void prepare(Source& game, int defense) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& native = check_native(move, kEffect, {});
    const auto& choices = move.selection_effects();
    CHECK((move.id == kMove && move.type == SkillType::Physical && move.power == 40 && move.accuracy == 95 &&
           !move.must_hit && move.priority == 0 && move.maxPP == 40 && move.pp == 40 && move.critical_strike_rate == 0.0f &&
           move.effectBranches().size() == 1 && move.carryEffects.empty() && native.args.owned_int_args == std::vector{kOwner,kFoe} &&
           native.args.vec_count == 0 && choices.size() == 1 && Skills::is_base_priority_effect(choices[0].effect) &&
           choices[0].registerState == State::BATTLE_FIRST_MOVE_RIGHT), "complete DB attack: natural 95 accuracy, native zero args, and preserved base selection");
    const auto& boost = pet(ctx, kFoe).skills[0];
    const auto& drop = pet(ctx, kOwner).skills[2];
    const auto& growl = pet(ctx, kOwner).skills[3];
    const auto& self_def = pet(ctx, kOwner).skills[4];
    check_native(boost, 4, {kDefense, 100, 2});
    check_native(drop, 5, {kDefense, 100, -2});
    check_native(growl, 5, {kAttack, 100, -1});
    check_native(self_def, 4, {kDefense, 100, 1});
    CHECK(boost.id == kBoost && drop.id == kDrop && growl.id == kGrowl && self_def.id == kSelfDef &&
          boost.must_hit && !drop.must_hit && !self_def.must_hit, "natural fixture moves, including the matching attack-side accuracy draws");
    const int growl_pp = growl.pp;
    both(game, Action::SelectSkill, 3, Action::Skip);
    CHECK_EQ(growl.pp, growl_pp - 1, "actual 20002 spends PP applying the negative Attack control");
    const auto& setup = defense > 0 ? self_def : drop;
    const int pp = setup.pp, foe_pp = boost.pp;
    both(game, Action::SelectSkill, defense > 0 ? 4 : 2, defense >= 0 ? Action::SelectSkill : Action::Skip);
    CHECK(setup.pp == pp - 1 && boost.pp == foe_pp - int(defense >= 0), "the genuine Defense setup spends PP");
    check_view(ctx, defense, defense);
    CHECK(!battle_int_slot(ctx, kMask) && !battle_int_slot(ctx, kSavedDefense) && !record(ctx, kFirst) && !record(ctx, kSecond),
          "no effect-specific state is seeded by the fixture");
}

int landed(const BattleContext& ctx, std::size_t from, int hp, int id, State damage) {
    const int red = hp - pet(ctx, kFoe).hp();
    const auto& hit = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
    CHECK(red > 0 && ctx.ws.raw_attack_damage[kOwner] == red && hit.valid && hit.actor == kOwner &&
          hit.amount == red && hit.kind == static_cast<int>(DamageKind::NORMAL), "real red HP lost matches the damage ledger");
    CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == id;
    }), 1, "authentic move executed once");
    CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.state == static_cast<int>(damage) && e.amount == red;
    }), 1, "real owner/target red damage landed at the expected attack handler");
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED || e.type == EventType::EVENT_SKILL_INVALID;
    }), 0, "attacking only changed the temporary view, not actual stages or hit validity");
    return red;
}

// A real synchronous FSM step, only to observe intermediate state. Debug mode
// is off before the next decision, so clone admission uses the ordinary API.
void step_to(BattleContext& ctx, State target) {
    for (int n = 0; n < 45 && ctx.currentState != target; ++n) {
        CHECK(!ctx.need_input() && !ctx.finish_flag, "must reach the next timing without extra input");
        ctx.m_fsm->run(&ctx);
    }
    CHECK(ctx.currentState == target, "real FSM reached timing " << static_cast<int>(target));
}

int observe(Source& game, int defense, bool second = false) {
    auto& ctx = game.context();
    const int cast = ctx.roundCount, hp = pet(ctx, kFoe).hp();
    const auto& move = pet(ctx, kOwner).skills[0];
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto effect = second ? State::BATTLE_SECOND_SKILL_EFFECT : State::BATTLE_FIRST_SKILL_EFFECT;
    const auto damage = second ? State::BATTLE_SECOND_ATTACK_DAMAGE : State::BATTLE_FIRST_ATTACK_DAMAGE;
    const auto after = second ? kSecond : kFirst;
    ctx.debug_step_mode = true;
    submit(game, kOwner, Action::SelectSkill);
    submit(game, kFoe, Action::Skip);
    step_to(ctx, effect);
    CHECK(ctx.is_second_mover(kOwner) == second && !ctx.ws.attack_credential[kOwner].must_hit &&
          !ctx.ws.attack_credential[kOwner].force_execute, "exercise the native 95% hit, not a fabricated hit credential");
    check_view(ctx, defense, defense);
    CHECK(pet(ctx, kFoe).hp() == hp && !battle_int_slot(ctx, kMask), "before SKILL_EFFECT no view change or damage occurred");
    step_to(ctx, damage);
    const int effective = defense > 0 ? -defense : defense;
    check_view(ctx, defense, effective);
    CHECK(pet(ctx, kFoe).hp() == hp && battle_int_slot(ctx, kMask) == (defense > 0 ? 1 << kDefense : 0),
          "the original pending mask is set only for the actually flipped view, before red damage");
    if (defense > 0) {
        CHECK(battle_int_slot(ctx, kSavedDefense) == defense && !battle_int_slot(ctx, kSavedBase + kAttack),
              "the real temporary positive-only rewrite records the typed original Defense, not the existing negative Attack");
        check_records(ctx, cast, false);
    } else {
        CHECK(!battle_int_slot(ctx, kSavedDefense) && !record(ctx, kFirst) && !record(ctx, kSecond),
              "the genuine nonpositive target needs no save or restore record");
    }
    step_to(ctx, after);
    const int red = landed(ctx, from, hp, kMove, damage);
    check_view(ctx, defense, effective);
    CHECK(battle_int_slot(ctx, kMask) == (defense > 0 ? 1 << kDefense : 0), "damage did not consume the restore mask early");
    ctx.m_fsm->run(&ctx);
    check_view(ctx, defense, defense);
    CHECK(battle_int_slot(ctx, kMask) == 0 && move.pp == pp - 1, "owner's actual AFTER_ACTION restored the view, cleared mask, and paid PP");
    if (defense > 0) check_records(ctx, cast, false);
    ctx.debug_step_mode = false;
    ctx.m_fsm->run(&ctx);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, cast + 1, "the next decision is one round after the hit");
    if (defense > 0) {
        check_records(ctx, cast, true);
        check_saved(ctx, defense);
    }
    std::cout << "1767: " << (second ? "SECOND" : "FIRST") << " physical red " << red
              << ", Defense stage " << defense << ", damage view " << effective << ", restored view "
              << ctx.ws.view_levels[kFoe][kDefense] << std::endl;
    return red;
}

int play_hit(auto& game, int slot, int defense, int foe_attack = -1) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const auto& skill = pet(ctx, kOwner).skills[slot];
    const int pp = skill.pp, hp = pet(ctx, kFoe).hp();
    both(game, Action::SelectSkill, slot, Action::Skip);
    check_view(ctx, defense, defense, foe_attack);
    CHECK_EQ(skill.pp, pp - 1, "actual attack pays one PP");
    const auto damage = ctx.is_second_mover(kOwner) ? State::BATTLE_SECOND_ATTACK_DAMAGE : State::BATTLE_FIRST_ATTACK_DAMAGE;
    return landed(ctx, from, hp, skill.id, damage);
}

void compare(const BattleContext& wanted, const BattleContext& got, const char* label) {
    StoredCheckpoint(wanted).matches(got, label);
    CHECK(wanted.abnormal_status_end_round == got.abnormal_status_end_round, label << ": exact raw anomaly timers");
    for (int i = 0; i < 2; ++i) {
        CHECK(std::equal(std::begin(wanted.ws.view_levels[i]), std::end(wanted.ws.view_levels[i]), std::begin(got.ws.view_levels[i])),
              label << ": exact raw views");
    }
}

void test_clone() {
    Source mother(fixture(), kSeed), straight(fixture(), kSeed), negative(fixture(), kSeed), neutral(fixture(), kSeed);
    prepare(mother, 2);
    prepare(straight, 2);
    prepare(negative, -2);
    prepare(neutral, 0);
    CHECK(cursor(mother.context()) == cursor(negative.context()) && cursor(mother.context()) == cursor(neutral.context()),
          "natural fixture commands leave same-seed RNG at exactly the same cursor before the real attack");
    const int cast = mother.context().roundCount;
    const int transformed = observe(mother, 2);
    const int negative_red = observe(negative, -2);
    const int neutral_red = observe(neutral, 0);
    CHECK(transformed == negative_red && transformed > neutral_red && cursor(mother.context()) == cursor(negative.context()) &&
          cursor(mother.context()) == cursor(neutral.context()), "equal natural hit/variance rolls: real +2 mirrored to -2 does exactly genuine -2 damage, not neutral damage");
    CHECK_EQ(play_hit(straight, 0, 2), transformed, "straight native selections reproduce the actual mirrored red damage");
    const auto& root = mother.context();
    const StoredCheckpoint parked(root);
    compare(root, straight.context(), "same-seed stepped observation and independent straight play reach the same restored decision");
    for (const auto timing : {kFirst, kSecond}) {
        const auto name = std::to_string(static_cast<int>(timing)) + "_p0";
        CHECK(std::ranges::any_of(parked.state.at("skillEffects").at(name).at("effects"), [](const auto& row) {
            return row.at("effectId") == kEffect && row.at("duration") == 1 && row.at("isExpired") == true;
        }), "fullstate exposes the expired native timing record rather than an active rewrite");
    }
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_records(replay, cast, true);
    check_view(replay, 2, 2);
    std::cout << "1767: expired restore records admitted" << std::endl;
    check_saved(replay, 2);
    compare(root, replay, "fork preserves actual typed history, restored view, PP/HP, stages, buckets, RNG and tape");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int old_hp = pet(root, kFoe).hp();
    both(*sibling, Action::Skip, 0, Action::ChoosePet, 1);
    CHECK(other.on_stage[kFoe] == 1 && !record(other, kFirst) && !record(other, kSecond), "legal target swap only cleans expired nodes on the sibling");
    check_view(other, 0, 0, 0);
    play_hit(*sibling, 0, 0, 0);
    check_saved(other, 2);
    CHECK(!record(other, kFirst) && !record(other, kSecond) && other.seerRobot[kFoe].elfPets[0].hp() == old_hp,
          "neutral reserve takes the real hit without a new flip or damage to the old target; old saved value is inert history");
    const StoredCheckpoint switched(other);
    parked.matches(root, "target-swap sibling cannot modify the source");
    parked.matches(replay, "target-swap sibling cannot modify replay");

    const auto paired = [&](auto action, const char* label) {
        const StoredCheckpoint before(straight.context());
        const auto result = action(*fork);
        before.matches(straight.context(), "replay commands cannot advance straight play");
        CHECK_EQ(action(straight), result, "same real decisions agree on their gameplay result");
        compare(straight.context(), replay, label);
        parked.matches(root, "the advanced replay did not alter the parked source");
        switched.matches(other, "the advanced replay did not alter the switch sibling");
        return result;
    };
    const int plain = paired([](auto& game) { return play_hit(game, 1, 2); }, "ordinary real hit uses restored +2 Defense");
    CHECK(plain < play_hit(neutral, 1, 0), "same-seed plain hit is mitigated by restored +2, not the previous damage view");
    check_saved(replay, 2);
    CHECK(!record(replay, kFirst) && !record(replay, kSecond), "expired records were physically removed by natural cleanup");
    paired([](auto& game) {
        both(game, Action::Skip, 0, Action::SelectSkill);
        check_view(game.context(), 4, 4);
        return game.context().ability_levels[kFoe][kDefense];
    }, "real repeat of 20052 raises authoritative Defense to +4");
    paired([](auto& game) {
        const int cast = game.context().roundCount;
        const int red = play_hit(game, 0, 4);
        check_saved(game.context(), 4);
        check_records(game.context(), cast, true);
        return red;
    }, "new native 37124 flips +4 and independently overwrites the saved history");
}

void test_second_mover() {
    Source game(fixture(true), kSeed);
    prepare(game, 2);
    observe(game, 2, true);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
    test_second_mover();
}
