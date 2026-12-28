// Effect 66 clone audit: the full DB move 10771 has just native [66:3].
// Its HIT installs a one-round probe, not an on-damage heal. At opponent-defeat
// timing the probe checks the on-stage foe's HP and last-damage actor. The
// forced replacement decision comes AFTER the probe ran but BEFORE it expires.
#include "clone_audit_harness.h"

#include <effects/spirit_lifecycle.h>
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kFront = 0;
constexpr int kCrystal = 10771, kBasic = 10037, kRecoil = 10043;
constexpr int kEffect = 66, kDenom = 3, kMaxHp = 4001;
constexpr State kProbe = State::BATTLE_OPPONENT_DEFEAT_STATUS;
constexpr unsigned kSeed = 1234u;

enum class Foe { Fragile, NeutralRecoil, GrassRecoil };

std::array<SeerRobot, 2> fixture(Foe variant = Foe::Fragile) {
    const bool recoil = variant != Foe::Fragile;
    const auto owner = scenario::make_pet(1, "audit owner", {kCrystal, kBasic, kBasic, kBasic, kBasic},
                                          200, recoil ? 150 : 600, recoil ? 15002 : kMaxHp);
    auto foe = scenario::make_pet(2, "audit foe", {kBasic, recoil ? kRecoil : kBasic, kBasic, kBasic, kBasic},
                                  100, 6000, recoil ? 300 : 55);
    if (variant == Foe::GrassRecoil) foe.elementalAttributes = {1, 0};  // Grass is immune to Light's red damage.
    const auto first = scenario::make_pet(3, "audit reserve 1", {kBasic, kBasic, kBasic, kBasic, kBasic}, 80, 60, 700);
    const auto second = scenario::make_pet(4, "audit reserve 2", {kBasic, kBasic, kBasic, kBasic, kBasic}, 60, 60, 900);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}), SeerRobot({foe, first, second, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

struct Exact {
    Checkpoint full;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::array<int, 12> attribution{};
    std::array<int, 2 * kSampleLevelSlots> stages{};
    explicit Exact(const BattleContext& ctx) : full(ctx), timers(ctx.abnormal_status_end_round) {
        for (int i = 0; i < 2; ++i) {
            std::copy_n(ctx.last_damage_actor[i], 6, attribution.begin() + i * 6);
            std::copy_n(ctx.ability_levels[i], kSampleLevelSlots, stages.begin() + i * kSampleLevelSlots);
        }
    }
    void matches(const BattleContext& ctx, const char* label) const {
        const Exact current(ctx);
        CHECK(timers == current.timers && attribution == current.attribution && stages == current.stages,
              label << ": raw abnormal timers, last damage actors, and stages match");
        full.matches(ctx, label);  // All roster HP/PP, bucket nodes/counts, RNG and exact tape.
    }
};

const ContinuousEffect* live(const BattleContext& ctx) {
    const ContinuousEffect* seen = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kProbe, kOwner)) {
        if (node.getEffectId() != kEffect || node.isExpired(ctx.roundCount) ||
            node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!seen, "one real 66 probe per stage/owner");
        seen = &node;
    }
    return seen;
}

void probe(const BattleContext& ctx, const char* marker) {
    const auto* n = live(ctx);
    CHECK(n, marker);
    CHECK(n->getTriggerState() == kProbe && n->owner() == kOwner && n->source_id_ == kEffect &&
          n->getRegisteredRound() == ctx.roundCount && n->getDurationRounds() == 1 && n->isRoundEffect() &&
          n->scope_ == EffectScope::ON_STAGE && !n->once_, "unchanged one-round, on-stage native probe metadata");
    const auto& e = *n->getEffect();
    CHECK((e.logic == pet(ctx, kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[0].effect.logic &&
           EffectFactory::is_clone_audited(e) && e.left_round == 1 && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner, kFoe, kDenom} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
          "audited native dispatch retains exact owned [owner, foe, 3] and the original lifetime");
}

const StateSample& sample(const BattleContext& ctx, std::size_t from, State s, int round) {
    const auto& tape = ctx.tape_.samples();
    const auto pos = std::find_if(tape.begin() + from, tape.end(), [&](const auto& x) {
        return x.state == static_cast<int>(s) && x.round == round;
    });
    CHECK(pos != tape.end(), "tape contains timing " << static_cast<int>(s));
    return *pos;
}

bool event_at(const StateSample& sample, State s, EventType type, int actor, int target, auto predicate) {
    return std::ranges::any_of(sample.events, [&](const auto& e) {
        return e.type == type && e.actor == actor && e.target == target &&
               e.state == static_cast<int>(s) && predicate(e);
    });
}

int heals(const BattleContext& ctx, std::size_t from) {
    return count_events(ctx, from, [](const auto& e) { return e.type == EventType::EVENT_HEAL_RESTORED; });
}

void death_decision(const BattleContext& ctx, int round) {
    CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && !ctx.finish_flag &&
          ctx.current_player_id_ == kFoe && ctx.roundCount == round && ctx.on_stage[kFoe] == kFront &&
          pet(ctx, kFoe).hp() == 0 && ctx.is_death_registered(kFoe, kFront),
          "FSM is waiting for the defeated foe's legal replacement in the same round");
}

void prepare(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& native = check_native(move, kEffect, {kDenom});
    CHECK((move.id == kCrystal && move.type == SkillType::Special && move.power == 100 &&
           move.accuracy == 100 && !move.must_hit && move.priority == 0 && move.maxPP == 5 && move.pp == 5 &&
           move.critical_strike_rate == 0.0f && move.effectBranches().size() == 1 && move.selection_effects().size() == 1 &&
           move.carryEffects.empty() && native.args.owned_int_args == std::vector{kOwner, kFoe, kDenom} &&
           native.args.vec_count == 0), "complete authentic 10771: do not force hit or remove/add any clause");
    const auto& selection = move.selection_effects().front();
    CHECK((selection.registerState == State::BATTLE_FIRST_MOVE_RIGHT && Skills::is_base_priority_effect(selection.effect) &&
           selection.effect.args.owned_int_args == std::vector{kOwner, kFoe, 0}), "retain assembled base-priority coeffect");
    const int round = ctx.roundCount;
    const int pp = pet(ctx, kFoe).skills[0].pp;
    submit(game, kOwner, Action::Skip);
    submit(game, kFoe, Action::SelectSkill, 0);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round + 1 && pet(ctx, kFoe).skills[0].pp == pp - 1 &&
          pet(ctx, kOwner).hp() > 0 && kMaxHp - pet(ctx, kOwner).hp() > kMaxHp / kDenom &&
          ctx.last_damage_actor[kOwner][kFront] == kFoe && !live(ctx),
          "authentic 10037 prep opened more than 1/3 missing HP, without a 66 effect");
}

void direct_ko(auto& game, bool carrier) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount, before = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp();
    const int slot = carrier ? 0 : 1;
    const int id = carrier ? kCrystal : kBasic;
    const auto& selected = pet(ctx, kOwner).skills[slot];
    const auto& rejected = pet(ctx, kFoe).skills[0];
    const int pp = selected.pp, foe_pp = rejected.pp;
    submit(game, kOwner, Action::SelectSkill, slot);
    submit(game, kFoe, Action::SelectSkill, 0);
    death_decision(ctx, round);
    CHECK(selected.pp == pp - 1 && rejected.pp == foe_pp && ctx.last_damage_actor[kFoe][kFront] == kOwner,
          "only the actual KO attacker paid PP; the victim's action was skipped");
    CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == id;
    }), 1, "identified the actual attack");
    constexpr State damage = State::BATTLE_FIRST_ATTACK_DAMAGE;
    constexpr State death = State::BATTLE_FIRST_MOVER_DEATH;
    const auto& red = sample(ctx, from, damage, round);
    const auto& ko = sample(ctx, from, death, round);
    const auto& check = sample(ctx, from, kProbe, round);
    CHECK(red.hp[kFoe] == 0 && red.hp[kOwner] == before && red.pet_slot[kFoe] == kFront &&
          event_at(red, damage, EventType::EVENT_TAKE_DAMAGE, kOwner, kFoe, [&](const auto& e) {
              return foe_hp > 0 && e.amount == foe_hp && e.damage_kind == static_cast<int>(DamageKind::NORMAL);
          }) && event_at(red, damage, EventType::EVENT_HP_EXHAUSTED, kOwner, kFoe, [](const auto& e) {
              return e.damage_kind == static_cast<int>(DamageKind::NORMAL);
          }), "10771 (or control attack) really zeroed the on-stage foe with red damage; no heal yet");
    const auto genuine = [](const auto& e) {
        return e.slot == kFront && e.cause == static_cast<int>(DefeatCause::DAMAGE);
    };
    CHECK(red.seq < ko.seq && ko.seq < check.seq && ko.hp[kOwner] == before &&
          event_at(ko, death, EventType::EVENT_DEATH, kOwner, kFoe, genuine) &&
          event_at(ko, death, EventType::EVENT_OPPONENT_DEFEATED, kOwner, kFoe, genuine),
          "real damage defeat with side/slot attribution predates the probe, with no instant heal");
    const int amount = carrier ? kMaxHp / kDenom : 0;
    CHECK_EQ(heals(ctx, from), carrier ? 1 : 0, "only 10771 with an attributed knockout heals");
    CHECK(check.hp[kOwner] == before + amount && pet(ctx, kOwner).hp() == before + amount &&
          check.hp[kFoe] == 0 && check.pet_slot[kFoe] == kFront, "HP increases by floor(max HP/3) only at opponent defeat timing");
    if (carrier) {
        CHECK(event_at(check, kProbe, EventType::EVENT_HEAL_RESTORED, -1, kOwner, [&](const auto& e) { return e.amount == amount; }),
              "heal primitive delivers the exact owner recovery at the native timing");
        probe(ctx, "real death decision retains the live native 66 probe");
        std::cout << "effect 66: r" << round << " red " << foe_hp << " -> 0; owner " << before << " -> "
                  << pet(ctx, kOwner).hp() << " at opponent defeat timing (+" << amount << ")" << std::endl;
    } else {
        CHECK(!live(ctx), "ordinary direct knockout did not create effect 66");
    }
}

void replace(auto& game, int slot) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const int before = pet(ctx, kOwner).hp(), round = ctx.roundCount;
    submit(game, kFoe, Action::ChoosePet, slot);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round + 1 && ctx.on_stage[kFoe] == slot && !live(ctx) &&
          pet(ctx, kOwner).hp() == before && heals(ctx, from) == 0,
          "forced replacement starts the next round; 66 naturally expires without a second heal");
    constexpr State choice = State::CHOOSE_AFTER_DEATH;
    const auto& switched = sample(ctx, from, choice, round);
    CHECK(switched.pet_slot[kFoe] == slot && std::ranges::any_of(switched.events, [](const auto& e) {
        return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kFoe && e.target == kOwner &&
               e.switch_cause == static_cast<int>(SwitchCause::DEATH);
    }), "actual forced switch and its cause appear on the tape");
}

void nonlethal(auto& game) {
    const auto& ctx = game.context();
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx, kFoe).hp(), before = pet(ctx, kOwner).hp(), round = ctx.roundCount;
    const auto& move = pet(ctx, kOwner).skills[0];
    const int pp = move.pp;
    submit(game, kOwner, Action::SelectSkill, 0);
    submit(game, kFoe, Action::Skip);
    fresh_decision(ctx);
    const auto& check = sample(ctx, from, kProbe, round);
    CHECK(move.pp == pp - 1 && 0 < pet(ctx, kFoe).hp() && pet(ctx, kFoe).hp() < hp &&
          ctx.last_damage_actor[kFoe][ctx.on_stage[kFoe]] == kOwner &&
          check.hp[kFoe] > 0 && check.hp[kOwner] == before && pet(ctx, kOwner).hp() == before && heals(ctx, from) == 0,
          "the full carrier hit a living reserve and was attributed to the owner, but nonlethal damage did not heal");
}

// Full 10043 [6:4] is unaudited; this corroboration is straight play only.
// Recoil is uncredited pink damage and doesn't replace last_damage_actor.
// Both foes die from recoil, but only the one 10771 actually scratched is
// credited to the owner by the original defeat probe. This is not an
// additional rule or an assertion that the red blow itself was lethal.
void test_attribution(Foe variant) {
    Source game(fixture(variant), kSeed);
    const auto& ctx = game.context();
    const auto& recoil = pet(ctx, kFoe).skills[1];
    const auto& nodes = recoil.effectBranches().at(SkillExecResult::HIT);
    CHECK((recoil.id == kRecoil && nodes.size() == 1 && nodes[0].effect.id == 6 &&
           nodes[0].effect.args.owned_int_args == std::vector{0, 1, 4}), "unmodified foe recoil skill 10043 [6:4]");
    for (int i = 0; i < 2; ++i) {
        submit(game, kOwner, Action::Skip);
        submit(game, kFoe, Action::SelectSkill, 0);
        fresh_decision(ctx);
    }
    CHECK_EQ(ctx.last_damage_actor[kFoe][kFront], -1, "foe was never damaged during setup");
    const auto from = ctx.tape_.samples().size();
    const int round = ctx.roundCount, pp = recoil.pp, hp = pet(ctx, kFoe).hp();
    const auto& crystal = pet(ctx, kOwner).skills[0];
    const int crystal_pp = crystal.pp;
    submit(game, kOwner, Action::SelectSkill, 0);
    submit(game, kFoe, Action::SelectSkill, 1);
    death_decision(ctx, round);
    probe(ctx, "an authentic 10771 hit armed 66 even though its red damage was not lethal");
    constexpr State red = State::BATTLE_FIRST_ATTACK_DAMAGE;
    constexpr State pink = State::BATTLE_SECOND_ATTACK_DAMAGE;
    constexpr State death = State::BATTLE_SECOND_MOVER_DEATH;
    const auto& first = sample(ctx, from, red, round);
    const auto& second = sample(ctx, from, pink, round);
    const auto& ko = sample(ctx, from, death, round);
    const auto& check = sample(ctx, from, kProbe, round);
    const bool credited = variant == Foe::NeutralRecoil;
    const int actor = credited ? kOwner : -1;
    CHECK(recoil.pp == pp - 1 && crystal.pp == crystal_pp - 1 && 0 < first.hp[kFoe] &&
          (credited ? first.hp[kFoe] < hp : first.hp[kFoe] == hp) && second.hp[kFoe] == 0 && second.hp[kOwner] > 0 &&
          event_at(second, pink, EventType::EVENT_TAKE_PINK_DAMAGE, -1, kFoe, [&](const auto& e) { return e.amount == first.hp[kFoe]; }),
          "both actual skills paid PP: Light vs Grass did no red damage, and the foe died only to its own uncredited recoil");
    CHECK(ctx.last_damage_actor[kFoe][kFront] == actor && first.seq < second.seq && second.seq < ko.seq && ko.seq < check.seq &&
          event_at(ko, death, EventType::EVENT_DEATH, actor, kFoe, [](const auto& e) { return e.slot == kFront; }),
          "uncredited recoil leaves the previous red-damage attribution unchanged");
    const int amount = credited ? check.max_hp[kOwner] / kDenom : 0;
    CHECK(check.hp[kOwner] == ko.hp[kOwner] + amount && heals(ctx, from) == int(credited),
          "with 66 armed a real but uncredited death cannot heal; a credited recoil death does");
    if (credited) {
        CHECK(event_at(check, kProbe, EventType::EVENT_HEAL_RESTORED, -1, kOwner, [&](const auto& e) { return e.amount == amount; }),
              "even the credited recoil case heals through the original opponent defeat timing");
    }
    std::cout << "effect 66: recoil KO attribution " << actor << ", heal " << amount << std::endl;
}

void test() {
    Source mother(fixture(), kSeed);
    Source straight(fixture(), kSeed);
    prepare(mother);
    prepare(straight);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(straight.context(), "independent same-seed prep");
    auto attack = mother.clone();
    parked.matches(attack->context(), "legal pre-hit decision cloned without modifying the carrier");
    auto ordinary = mother.clone();
    direct_ko(*ordinary, false);
    const Exact ordinary_ko(ordinary->context());
    parked.matches(root, "ordinary KO did not modify root");
    parked.matches(attack->context(), "ordinary KO did not modify its sibling");

    direct_ko(*attack, true);
    parked.matches(straight.context(), "clone KO did not modify independent straight play");
    direct_ko(straight, true);
    const auto& dead = attack->context();
    const Exact killed(dead);
    killed.matches(straight.context(), "same-seed real KO timing, exact heal and native probe agree");
    parked.matches(root, "carrier KO did not modify the root");
    ordinary_ko.matches(ordinary->context(), "carrier KO did not modify the ordinary KO sibling");
    const auto shown = std::to_string(static_cast<int>(kProbe)) + "_p0";
    CHECK(std::ranges::any_of(killed.full.state.at("skillEffects").at(shown).at("effects"), [](const auto& row) {
        return row.at("effectId") == kEffect && row.at("duration") == 1 && row.at("scope") == 0;
    }), "fullstate exposes 66 at the live forced-choice decision");

    std::string error;
    auto replay = attack->clone(error);
    CHECK(replay, "live 66 forced-replacement decision admitted through the real clone API: " << error);
    death_decision(replay->context(), dead.roundCount);
    probe(replay->context(), "66 clone materialized the actual live defeat probe at forced replacement");
    killed.matches(replay->context(), "clone copies the actual live timed probe and nondefault defeat state");

    auto sibling = attack->clone(error);
    CHECK(sibling, error);
    replace(*sibling, 2);
    nonlethal(*sibling);
    const Exact other(sibling->context());
    killed.matches(dead, "alternate replacement cannot expire the source node");
    killed.matches(replay->context(), "alternate replacement cannot expire the replay node");
    replace(*replay, 1);
    killed.matches(straight.context(), "replay replacement did not modify the independent game");
    replace(straight, 1);
    Exact(straight.context()).matches(replay->context(), "same-seed forced replacement and expiry");
    nonlethal(*replay);
    nonlethal(straight);
    Exact(straight.context()).matches(replay->context(), "same-seed continuation after nonlethal carrier hit");
    other.matches(sibling->context(), "continuation did not modify divergent replacement sibling");
    killed.matches(dead, "continuation did not modify the original live defeat probe");
    parked.matches(root, "continuation did not modify original pre-hit decision");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_attribution(Foe::GrassRecoil);
    test_attribution(Foe::NeutralRecoil);
    test();
}
