// Effect 761: whole 26968 [761:3,50] changes the opposing real heal
// immediately and keeps the original ROUND_START bridge, including its reset.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 26968, kHeal = 20309, kAttack = 10037;
constexpr int kRounds = 3, kReduction = 50, kMaxHp = 6000, kFullHeal = kMaxHp / 3;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 3200, 6000);
    const auto foe = scenario::make_pet(2, "audit fixture", {kHeal, kAttack, kAttack, kAttack, kAttack}, 100, 100, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kHeal, kAttack, kAttack, kAttack, kAttack}, 90, 100, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const ContinuousEffect* tick(const BattleContext& ctx) {
    for (const auto& [key, node] : ctx.skills_effects.at(State::BATTLE_ROUND_START, kOwner)) {
        if (node.getEffectId() == 761 && !node.isExpired(ctx.roundCount) && node.valid_id_ == ctx.round_effect_valid_id[kOwner]) return &node;
    }
    return nullptr;
}

void check_tick(const BattleContext& ctx, int cast) {
    const auto* node = tick(ctx);
    CHECK(node, "761 clone materialized the actual live heal-reset bridge");
    const auto& effect = *node->getEffect();
    CHECK(node->getRegisteredRound() == cast && node->getDurationRounds() == kRounds + 1 &&
              node->getTriggerState() == State::BATTLE_ROUND_START && node->source_id_ == 761 && node->owner() == kOwner &&
              node->scope_ == EffectScope::ON_STAGE && !node->once_ && node->isRoundEffect(),
          "the original helper preserves caster scope and the extra reset round");
    CHECK(EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
              effect.args.owned_int_args == std::vector({kOwner, kFoe, kRounds, kReduction, 0, cast}),
          "the real timer carries the original sides, magnitude, preexisting modifier and arm round");
}

void heal(auto& fight, int modifier, bool pressure = false, bool cast = false) {
    const auto& ctx = fight.context();
    const int before = pet(ctx, kFoe).hp(), caster_pp = pet(ctx, kOwner).skills[0].pp, heal_pp = pet(ctx, kFoe).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    submit(fight, kOwner, pressure || cast ? Action::SelectSkill : Action::Skip, pressure ? 1 : 0);
    submit(fight, kFoe, Action::SelectSkill, 0);
    fresh_decision(ctx);
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, heal_pp - 1, "the original 20309 restoration spent a real PP");
    int damage = 0;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
                e.damage_kind == static_cast<int>(DamageKind::NORMAL)) damage += e.amount;
        }
    }
    CHECK(pressure ? damage > 0 : damage == 0, "only the actual preceding attack contributes new red damage to the heal gap");
    if (cast) {
        CHECK(ctx.ws.skill_exec_result[kOwner] == SkillExecResult::HIT && pet(ctx, kOwner).skills[0].pp == caster_pp - 1 &&
                  !ctx.is_second_mover(kOwner), "the authentic 98%-accurate caster hit before the actual heal");
    }
    const int gap = kMaxHp - before + damage;
    const int expected = kFullHeal * (100 + modifier) / 100;
    CHECK(gap >= expected, "the genuine missing HP is large enough to distinguish the original heal multiplier");
    CHECK_EQ(pet(ctx, kFoe).hp(), before - damage + expected, "761 changes the actual recovered HP, not the unmodified DB amount");
    CHECK_EQ(ctx.ws.last_heal_amount[kFoe], expected, "the genuine healing ledger records the exact result");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kFoe && e.amount == expected;
    }), 1, "the healing tape records one actual restoration with the original source");
    CHECK_EQ(ctx.heal_mod_pct[kFoe], modifier, "the original live or reset multiplier matches the real heal");
}

void damage(auto& fight, bool switching = false) {
    const auto& ctx = fight.context();
    const int slot = switching ? 1 : ctx.on_stage[kFoe];
    const int hp = ctx.seerRobot[kFoe].elfPets[slot].hp(), pp = pet(ctx, kOwner).skills[1].pp;
    submit(fight, kOwner, Action::SelectSkill, 1);
    submit(fight, kFoe, switching ? Action::ChoosePet : Action::Skip, switching ? 1 : 0);
    fresh_decision(ctx);
    CHECK(ctx.on_stage[kFoe] == slot && pet(ctx, kFoe).hp() > 0 && pet(ctx, kFoe).hp() < hp &&
              pet(ctx, kOwner).skills[1].pp == pp - 1, "an actual original landed attack wounds the selected live recipient");
}

int prepare(Source& fight) {
    const auto& ctx = fight.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 98 && !move.must_hit &&
              move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty(), "use the unchanged full real 26968");
    check_native(move, 761, {kRounds, kReduction});
    check_native(pet(ctx, kFoe).skills[0], 43, {3});
    damage(fight);
    damage(fight);
    const int cast = ctx.roundCount;
    CHECK_EQ(ctx.heal_mod_pct[kFoe], 0, "the acquired heal reduction is not a seeded battle override");
    heal(fight, -kReduction, false, true);
    check_tick(ctx, cast);
    return cast;
}

void test_window() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u);
    const int cast = prepare(mother), straight_cast = prepare(direct);
    CHECK_EQ(straight_cast, cast, "independent preparation reached the same original arm round");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "real reduced heals and continuations agree before branching");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.heal_mod_pct[kFoe], -kReduction, "761 clone retained the original negative heal modifier");
    check_tick(replay, cast);
    parked.matches(replay, "both the real scalar and original reset bridge were copied");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int old_hp = pet(other, kFoe).hp();
    damage(*sibling, true);
    heal(*sibling, -kReduction);
    CHECK(other.on_stage[kFoe] == 1 && other.seerRobot[kFoe].elfPets[0].hp() == old_hp,
          "the legitimate alternate heal is on the replacement, while the original owner window still applies");
    parked.matches(root, "alternate recipient does not affect source HP or window");
    parked.matches(replay, "alternate recipient does not affect the independent replay");
    const Checkpoint switched(other);
    for (int i = 0; i < 3; ++i) {
        const bool reset = i == 2;
        const Checkpoint prior(direct.context());
        heal(*fork, reset ? 0 : -kReduction, i > 0);
        prior.matches(direct.context(), "replay does not advance independent straight play");
        parked.matches(root, "replay does not consume the source modifier or reset bridge");
        switched.matches(other, "replay does not advance the alternative target");
        heal(direct, reset ? 0 : -kReduction, i > 0);
        Checkpoint(direct.context()).matches(replay, "actual HP, PP, buckets, RNG and tape match through the restore round");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
    CHECK(!tick(replay) && replay.heal_mod_pct[kOwner] == 0 && replay.heal_mod_pct[kFoe] == 0,
          "the genuine reset bridge expires after restoring the previous zero modifier");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_window();
}
