// Effect 1065: DB move 25551 retains [693:2,100; 191:4; 1065:4,3,2].
// effect_batch8.cpp doubles the nominal heal strictly below half HP before
// healing, then deals the actual HP gained as PERCENT_VALUE damage. Fork
// with both AFTER_ACTION ticks, the 693 window, and the two real 191 tickets.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kSustain = 1065;
constexpr int kWard = 191;
constexpr int kAmp = 693;
constexpr int kMove = 25551;
constexpr int kAttack = 10037;
constexpr int kAgility = 20017;
constexpr int kSwordsDance = 20010;
constexpr int kOwnerMax = 1200;
constexpr int kFoeMax = 3500;
constexpr int kLowDenom = 2;
constexpr int kHealDenom = 3;
constexpr int kHalf = kOwnerMax / kLowDenom;
constexpr int kBaseHeal = kOwnerMax / kHealDenom;
constexpr int kInitialHp = 100;
constexpr int kWindow = 4;
constexpr int kWardWindow = 4;
constexpr int kAmpWindow = 2;
constexpr int kAmpPct = 100;
constexpr unsigned kSeed = 1234u;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION;
constexpr State kSecond = State::BATTLE_SECOND_AFTER_ACTION;
constexpr State kAmpTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture(int initial_hp) {
    auto owner = scenario::make_pet(1, "audit caster", {kMove, kAttack, kSwordsDance, kAttack, kAttack},
                                    200, 80, kOwnerMax);
    owner.hp() = initial_hp;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack},
                                           150, 80, kOwnerMax);
    const auto foe = scenario::make_pet(3, "audit opponent", {kAgility, kAttack, kAttack, kAttack, kAttack},
                                       120, 80, kFoeMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

struct Logic {
    EffectFn sustain;
    EffectFn amp;
};

Logic check_carrier(const Skills& skill) {
    CHECK(skill.id == kMove && skill.type == SkillType::Attribute && skill.power == 0 &&
              skill.must_hit && skill.priority == 0 && skill.maxPP == 5 && skill.carryEffects.empty(),
          "use the unchanged DB carrier");
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
              Skills::is_base_priority_effect(selection.front().effect), "only base priority is registered on selection");
    const auto& branches = skill.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit != branches.end() && hit->second.size() == 3,
          "all three original clauses are in the HIT branch");
    const auto check = [&](int i, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[i];
        const auto& e = node.effect;
        const auto& args = e.args.owned_int_args;
        CHECK(e.id == id && e.logic && e.logic == EffectFactory::getInstance().getEffect(id).logic &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  node.registerState == State::BATTLE_FIRST_SKILL_EFFECT && e.left_round == 0 &&
                  args.size() == payload.size() + 2 && std::equal(payload.begin(), payload.end(), args.begin() + 2),
              "retain the exact native cast clause for " << id);
        return e.logic;
    };
    const auto amp = check(0, kAmp, {kAmpWindow, kAmpPct});
    check(1, kWard, {kWardWindow});
    return {check(2, kSustain, {kWindow, kHealDenom, kLowDenom}), amp};
}

const ContinuousEffect* live_tick(const BattleContext& ctx, State timing, int id) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
        (void)key;
        if (node.getEffectId() != id || !node.isRoundEffect() || node.isActionOneShot() ||
            node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        CHECK(!found, "only one live node per timing and source ID: " << id);
        found = &node;
    }
    return found;
}

void check_tick(const ContinuousEffect& node, State timing, int id, int start, int rounds,
                EffectFn logic, const std::vector<int>& payload) {
    CHECK(node.owner() == kOwner && node.getTriggerState() == timing && node.source_id_ == id &&
              node.scope_ == EffectScope::ON_STAGE && !node.once_ &&
              node.getRegisteredRound() == start && node.getDurationRounds() == rounds,
          "preserve the original window metadata for " << id);
    const auto& effect = *node.getEffect();
    CHECK((effect.logic == logic && EffectFactory::is_clone_audited(effect) && !effect.args.extra &&
           effect.args.owned_int_args == payload && effect.args.owned_vec_offsets == std::vector{0} &&
           effect.args.owned_vec_sizes == std::vector{static_cast<int>(payload.size())}),
          "use the same audited cast function and the exact owned tick slice for " << id);
}

void check_sustain(const BattleContext& ctx, int start, EffectFn logic, bool live) {
    for (const auto timing : {kFirst, kSecond}) {
        const auto* node = live_tick(ctx, timing, kSustain);
        if (live) {
            // MUT(skills_effects): this check precedes the generic fork snapshot comparison.
            CHECK(node, "1065 live AFTER_ACTION node survived skills_effects cloning");
            check_tick(*node, timing, kSustain, start, kWindow, logic, {kOwner, kFoe, kHealDenom, kLowDenom});
        } else {
            CHECK(!node, "no live 1065 remains at either AFTER_ACTION timing");
        }
    }
}

void check_amp(const BattleContext& ctx, int start, EffectFn logic) {
    const auto* node = live_tick(ctx, kAmpTiming, kAmp);
    CHECK(node, "the genuine 693 ROUND_START window is live");
    check_tick(*node, kAmpTiming, kAmp, start, kAmpWindow, logic, {kOwner, kFoe, kAmpPct});
}

void check_ward(const BattleContext& ctx, int start, bool live) {
    int immunity = 0, reflection = 0;
    for (const auto& ticket : ctx.rule_center_.entries()) {
        if (ticket.source_effect_id != kWard) continue;
        // IMMUNE is absolute; REFLECT carries a separate round countdown.
        if (ticket.category == RuleCategory::IMMUNE && ctx.rule_center_.is_expired(ticket, ctx.roundCount)) continue;
        if (ticket.category == RuleCategory::REFLECT && ticket.remaining_rounds <= 0) continue;
        CHECK(ticket.source_owner == kOwner && ticket.target == kOwner && ticket.source_slot == -1 &&
                  ticket.scope == EffectScope::ON_STAGE && ticket.remaining_counts == 0,
              "191 kept the original on-stage ticket ownership");
        if (ticket.category == RuleCategory::IMMUNE) {
            ++immunity;
            CHECK(ticket.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
                      ticket.tier == static_cast<int>(ImmunityTier::Modern) && ticket.anomaly_mask == 0 &&
                      ticket.coverage == coverage_all() && !ticket.soul && ticket.register_round == start &&
                      ticket.remaining_rounds == kWardWindow, "191 retains a modern all-anomaly immunity ticket");
        } else if (ticket.category == RuleCategory::REFLECT) {
            ++reflection;
            CHECK_EQ(ticket.remaining_rounds, kWardWindow - (ctx.roundCount - start),
                     "191's separate reflection ticket counts down each round");
        }
    }
    CHECK_EQ(immunity, live ? 1 : 0, "one live 191 immunity ticket only inside the window");
    CHECK_EQ(reflection, live ? 1 : 0, "one live 191 reflection ticket only inside the window");
    CHECK_EQ(ctx.rule_center_.has_reflect(kOwner), live, "the RuleCenter reflection view agrees");
}

void check_display(const Checkpoint& checkpoint) {
    const auto& buckets = checkpoint.state.at("skillEffects");
    for (const auto timing : {kFirst, kSecond}) {
        const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
        CHECK(buckets.contains(key), "fullstate exposes both 1065 timing buckets");
        const auto& entries = buckets.at(key).at("effects");
        CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& e) {
            return e.at("effectId") == kSustain && e.at("sourceId") == kSustain &&
                   e.at("isRoundEffect") == true && e.at("isExpired") == false && e.at("invalidated") == false;
        }), "fullstate exposes the live 1065 node by ID and source");
    }
}

int hp(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]].hp();
}

struct BeforeRound {
    std::size_t from;
    int owner_hp;
    int foe_hp;
    explicit BeforeRound(const BattleContext& ctx)
        : from(ctx.tape_.samples().size()), owner_hp(hp(ctx, kOwner)), foe_hp(hp(ctx, kFoe)) {}
};

struct RedDamage { int dealt = 0; int taken = 0; };

RedDamage check_round(const BattleContext& ctx, const BeforeRound& before, State timing, int skill,
                      int heal, bool foe_attacks = false) {
    RedDamage red;
    int used = 0, healed = 0, pink = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner) {
                CHECK_EQ(e.skill_id, skill, "the caster used its selected DB skill");
                ++used;
            }
            if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) {
                CHECK_EQ(e.amount, heal, "1065 records actual HP restored");
                CHECK_EQ(e.state, static_cast<int>(timing), "1065 heals at the caster's AFTER_ACTION");
                ++healed;
            }
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.actor == kOwner && e.target == kFoe) {
                if (e.damage_kind == static_cast<int>(DamageKind::NORMAL)) {
                    red.dealt += e.amount;
                } else {
                    CHECK_EQ(e.damage_kind, static_cast<int>(DamageKind::PERCENT_VALUE), "1065 uses specified-value percent damage");
                    CHECK_EQ(e.amount, heal, "1065 deals actual HP gained, not the nominal heal or a fraction of foe HP");
                    CHECK_EQ(e.state, static_cast<int>(timing), "1065's pink damage shares the heal timing");
                    ++pink;
                }
            } else if (e.actor == kFoe && e.target == kOwner) {
                CHECK_EQ(e.damage_kind, static_cast<int>(DamageKind::NORMAL), "only the foe's red hit opens an HP deficit");
                CHECK_EQ(e.state, static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE), "the foe hit before the caster acted");
                red.taken += e.amount;
            }
        }
    }
    CHECK_EQ(used, skill > 0 ? 1 : 0, "skipping did not invoke a skill");
    CHECK_EQ(healed, heal > 0 ? 1 : 0, "exactly one heal when the 1065 tick restores HP");
    CHECK_EQ(pink, healed, "one equal pink hit per nonzero heal");
    CHECK_EQ(red.dealt > 0, skill == kAttack, "only the caster's basic attack deals normal damage");
    CHECK_EQ(red.taken > 0, foe_attacks, "the designated foe attack really made an HP deficit");
    CHECK_EQ(hp(ctx, kOwner), before.owner_hp - red.taken + heal, "caster HP balances red damage and actual restoration");
    CHECK_EQ(hp(ctx, kFoe), before.foe_hp - red.dealt - heal, "foe HP balances separate red and percent damage");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], heal, "the engine's actual-heal ledger agrees");
    return red;
}

Logic cast_window(Source& battle, int initial_hp, int expected_heal) {
    auto& ctx = battle.context();
    const auto& skill = ctx.getPet(kOwner).skills[0];
    const auto logic = check_carrier(skill);
    const int pp = skill.pp;
    const int start = ctx.roundCount;
    const BeforeRound before(ctx);
    CHECK_EQ(before.owner_hp, initial_hp, "the fixture starts at the intended HP threshold");
    submit(battle, kOwner, Action::SelectSkill);
    submit(battle, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, start + 1, "the real carrier completed its casting round");
    CHECK_EQ(skill.pp, pp - 1, "the whole carrier spent one PP");
    check_round(ctx, before, kFirst, kMove, expected_heal);
    check_sustain(ctx, start, logic.sustain, true);
    check_amp(ctx, start, logic.amp);
    check_ward(ctx, start, true);
    return logic;
}

void test_low_hp_sustain() {
    Source exactly_half(fixture(kHalf), kSeed);
    cast_window(exactly_half, kHalf, kBaseHeal); // Equality does not double either amount.
    Source one_below(fixture(kHalf - 1), kSeed);
    cast_window(one_below, kHalf - 1, kOwnerMax - (kHalf - 1)); // Doubled nominal heal, clamped to 601.

    Source mother(fixture(kInitialHp), kSeed);
    Source direct(fixture(kInitialHp), kSeed);
    const auto& root = mother.context();
    const int start = root.roundCount;
    const auto logic = cast_window(mother, kInitialHp, 2 * kBaseHeal);
    cast_window(direct, kInitialHp, 2 * kBaseHeal);
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent same-seed FSM reached the same live decision");

    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_sustain(replay, start, logic.sustain, true);
    check_amp(replay, start, logic.amp);
    check_ward(replay, start, true);
    const Checkpoint cloned(replay);
    check_display(cloned);
    parked.matches(replay, "clone retained the unmodified mixed-carrier decision");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& swapped = sibling->context();
    fresh_decision(swapped);
    CHECK_EQ(swapped.on_stage[kOwner], 1, "only the sibling switched");
    check_sustain(swapped, start, logic.sustain, false);
    CHECK(!live_tick(swapped, kAmpTiming, kAmp) && swapped.rule_center_.entries().empty(),
          "only the switched branch loses the 693 window and both 191 tickets");
    CHECK_EQ(swapped.seerRobot[kOwner].elfPets[0].hp(), hp(root, kOwner), "the benched caster retained its HP");
    CHECK_EQ(hp(swapped, kOwner), kOwnerMax, "the reserve retained its own HP");
    parked.matches(root, "the sibling did not change the mother");
    parked.matches(replay, "the sibling did not change the replay fork");
    const Checkpoint switched(swapped);

    const auto both = [&](int side, Action action, int slot = 0) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action, slot);
        before.matches(direct.context(), "fork input cannot advance direct play");
        parked.matches(root, "fork input cannot advance the parked mother");
        switched.matches(swapped, "fork input cannot advance the switched sibling");
        submit(direct, side, action, slot);
        Checkpoint(direct.context()).matches(replay, "same-seed clone and direct FSM agree after each input");
        CHECK_EQ(replay.ws.last_heal_amount[kOwner], direct.context().ws.last_heal_amount[kOwner], "heal ledgers agree");
    };

    BeforeRound before(replay);
    both(kOwner, Action::SelectSkill, 1);
    both(kFoe, Action::SelectSkill, 0); // Agility makes the foe faster from the following round.
    fresh_decision(replay);
    const auto first_red = check_round(replay, before, kFirst, kAttack, kOwnerMax - (kInitialHp + 2 * kBaseHeal));
    CHECK_EQ(replay.ws.damage_add_extra_mul[kOwner][0], kAmpPct, "693 supplied its actual extra attack multiplier");
    const int base = replay.ws.guard_detect_damage[kFoe];
    CHECK(base > 0 && first_red.dealt == base * (100 + kAmpPct) / 100,
          "693 amplified red damage, not the separately clamped 1065 pink hit");
    CHECK(!live_tick(replay, kAmpTiming, kAmp), "the actual 693 window expires before 1065 and 191");

    before = BeforeRound(replay);
    both(kOwner, Action::Skip);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    const auto skip_red = check_round(replay, before, kSecond, -1, 0, true);
    CHECK(skip_red.taken < kBaseHeal, "the skip left a real deficit smaller than one base heal");
    CHECK_EQ(replay.ws.damage_add_extra_mul[kOwner][0], 0, "expired 693 no longer writes its multiplier");
    check_sustain(replay, start, logic.sustain, true);
    check_ward(replay, start, true);

    before = BeforeRound(replay);
    both(kOwner, Action::SelectSkill, 2);
    both(kFoe, Action::SelectSkill, 0);
    fresh_decision(replay);
    check_round(replay, before, kSecond, kSwordsDance, skip_red.taken);
    CHECK_EQ(replay.roundCount, start + kWindow, "the original 1065 window reached expiry without a recast");
    check_sustain(replay, start, logic.sustain, false);
    check_ward(replay, start, false);

    before = BeforeRound(replay);
    both(kOwner, Action::SelectSkill, 2);
    both(kFoe, Action::SelectSkill, 1);
    fresh_decision(replay);
    fresh_decision(direct.context());
    check_round(replay, before, kSecond, kSwordsDance, 0, true);
    CHECK_EQ(replay.roundCount, start + kWindow + 1, "both FSMs advanced past the expiry probe");
    CHECK(replay.rule_center_.entries().empty(), "cleanup removed the expired 191 tickets");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_low_hp_sustain();
}
