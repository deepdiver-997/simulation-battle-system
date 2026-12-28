// 1709 clone audit: DB move 36573 (636 [0,15], 1709 [3]); real +2 boost,
// wound, priority hit, ICEBOUND, and surviving vs. actually defeated target.
// This records the existing d5_D26 winner, not the duplicate d5_D16 behavior:
// the timed bridge expires but the battle-scoped arm flag still prevents rearming.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Json = nlohmann::json;
constexpr int kOwner = 0, kFoe = 1, kMove = 36573, kWound = 10037, kBoost = 20010, kSand = 20025;
constexpr int kOwnerHp = 4500, kSurvives = 3900, kDefeated = 100, kReserveHp = 3600;
constexpr int kArm = 990170910, kIce = 15, kFrostbite = 5;
constexpr unsigned kSeed = 1234;
constexpr std::array kAfter{State::BATTLE_FIRST_AFTER_ACTION, State::BATTLE_SECOND_AFTER_ACTION};

std::array<SeerRobot, 2> fixture(int target_hp = kSurvives) {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kWound, kWound, kWound, kWound}, 80, 240, kOwnerHp);
    // make_pet normalizes crit rates; restore the authoritative, unmodified DB skill.
    owner.skills[0] = Skills(kMove);
    const auto foe = scenario::make_pet(2, "audit fixture", {kWound, kBoost, kSand, kWound, kWound}, 300, 1200, target_hp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kWound, kBoost, kSand, kWound, kWound}, 270, 700, kReserveHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

const int* arm(const BattleContext& ctx) {
    const auto iter = ctx.plugin_storage.find(kArm);
    return iter == ctx.plugin_storage.end() ? nullptr : storage_cast<int>(&iter->second);
}

void check_carrier(const BattleContext& ctx) {
    const auto& m = pet(ctx, kOwner).skills[0];
    CHECK(m.id == kMove && m.type == SkillType::Physical && m.element[0] == 46 && m.element[1] == 0 &&
              m.power == 85 && m.accuracy == 100 && !m.must_hit && m.critical_strike_rate == 6.25f &&
              m.priority == 3 && m.pp == 20 && m.maxPP == 20 && m.carryEffects.empty(),
          "use the original 36573 stats, PP, crit, accuracy and priority");
    const auto& raw = m.rawEffectRecords();
    CHECK((raw.size() == 2 && raw[0].effect_id == 636 && raw[0].args == std::vector<int>{0, 15} &&
           raw[1].effect_id == 1709 && raw[1].args == std::vector<int>{3}), "whole original DB chain and slices");
    const auto hit = m.effectBranches().find(SkillExecResult::HIT);
    CHECK(hit != m.effectBranches().end() && hit->second.size() == 2, "both actual HIT clauses are installed");
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const auto& e = hit->second[i].effect;
        const auto fn = EffectFactory::getInstance().getEffect(raw[i].effect_id).logic;
        CHECK(e.id == raw[i].effect_id && e.logic == fn && EffectFactory::is_clone_audited(e) &&
                  !Skills::is_parsed_unit_effect(e) && !e.args.extra && e.args.vec_count == 0 &&
                  e.args.owned_int_args.size() == raw[i].args.size() + 2 &&
                  std::equal(raw[i].args.begin(), raw[i].args.end(), e.args.owned_int_args.begin() + 2),
              "real native HIT clause, exact owned DB payload with no tick tag");
    }
}

// The shared Checkpoint rejects custom storage. Compare this fixture's exact typed
// storage as well as raw state not necessarily visible in the display projection.
struct Snapshot {
    Json state;
    StateTape tape;

    explicit Snapshot(const BattleContext& ctx)
        : state(Json::parse(ctx.getFullStateJson())), tape(ctx.tape_) {
        state.erase("uuid");
        state["testDecision"] = {static_cast<int>(ctx.currentState), ctx.roundCount, ctx.need_input(),
                                 ctx.operation_collected, ctx.finish_flag};
        state["testRng"] = {ctx.rng().state(), ctx.rng().draw_count()};
        state["testRawTimers"] = ctx.abnormal_status_end_round;
        state["testTypedStorage"] = Json::object();
        for (const auto& [key, value] : ctx.plugin_storage) {
            const auto* integer = storage_cast<int>(&value);
            CHECK(integer, "the fixture uses only typed int battle slots");
            state["testTypedStorage"][std::to_string(key)] = *integer;
        }
        for (int side = 0; side < 2; ++side) {
            Json slots = Json::array(), levels = Json::array();
            for (const auto& p : ctx.seerRobot[side].elfPets) {
                CHECK(p.on_stage_storage.empty() && p.soulmark_storage.empty(), "no hidden pet storage");
                Json pp = Json::array();
                for (const auto& m : p.skills) pp.push_back({m.id, m.pp, m.maxPP});
                slots.push_back({p.hp(), std::move(pp)});
            }
            for (int level : ctx.ability_levels[side]) levels.push_back(level);
            state["testRoster"].push_back({ctx.on_stage[side], std::move(slots), std::move(levels),
                                           ctx.ws.last_heal_amount[side], ctx.crit_happened[side]});
        }
        for (const auto* bucket : {&ctx.skills_effects, &ctx.soul_mark_effects, &ctx.suit_effects,
                                   &ctx.passive_effects, &ctx.updater_effects}) {
            Json entries = Json::array();
            for (const auto& [timing, sides] : bucket->all()) {
                for (int side = 0; side < 2; ++side) {
                    for (const auto& [key, node] : sides[side]) {
                        const auto& e = *node.getEffect();
                        entries.push_back({static_cast<int>(timing), side, key, node.source_id_, node.valid_id_,
                                           node.once_, static_cast<int>(node.scope_), static_cast<int>(node.kind_),
                                           node.getRegisteredRound(), node.getDurationRounds(), node.owner(),
                                           static_cast<int>(node.getTriggerState()), e.id, e.priority, e.owner, e.left_round,
                                           e.args.owned_int_args, e.args.owned_vec_offsets, e.args.owned_vec_sizes,
                                           reinterpret_cast<std::uintptr_t>(e.logic), e.args.parsed_unit.root_index});
                    }
                }
            }
            std::sort(entries.begin(), entries.end());
            state["testBuckets"].push_back({bucket->active_round_count(0), bucket->active_round_count(1),
                                            std::move(entries)});
        }
        CHECK(!tape.overflowed(), "compare the entire state tape");
    }

    void matches(const BattleContext& ctx, const char* label) const {
        const Snapshot other(ctx);
        CHECK(state == other.state, label << ": " << Json::diff(state, other.state).dump());
        CHECK(tape.samples() == other.tape.samples() && tape.next_seq() == other.tape.next_seq(),
              label << ": tape samples or cursor diverged");
    }
};

int bridges(const BattleContext& ctx) {
    int count = 0;
    for (const auto timing : kAfter) {
        for (const auto& [key, node] : ctx.skills_effects.at(timing, kOwner)) {
            if (node.getEffectId() == 1709) ++count;
        }
    }
    return count;
}

void check_bridges(const BattleContext& ctx, int cast_round, bool expired) {
    const auto fullstate = Json::parse(ctx.getFullStateJson());
    for (const auto timing : kAfter) {
        const auto& lane = ctx.skills_effects.at(timing, kOwner);
        const auto is_1709 = [](const auto& entry) { return entry.second.getEffectId() == 1709; };
        CHECK_EQ(std::count_if(lane.begin(), lane.end(), is_1709), 1, "each original AFTER_ACTION lane holds one node");
        const auto& node = std::find_if(lane.begin(), lane.end(), is_1709)->second;
        const auto& e = *node.getEffect();
        CHECK(node.source_id_ == 1709 && node.owner() == kOwner && node.getTriggerState() == timing &&
                  node.valid_id_ == ctx.round_effect_valid_id[kOwner] && node.scope_ == EffectScope::ON_STAGE &&
                  !node.once_ && node.getRegisteredRound() == cast_round && node.getDurationRounds() == 1 &&
                  node.isExpired(ctx.roundCount) == expired && EffectFactory::is_clone_audited(e),
              "both original one-round nodes preserve timing, source, epoch, scope and expiry");
        CHECK((e.args.owned_int_args == std::vector<int>{kOwner, kFoe, 3} &&
               e.args.owned_vec_offsets == std::vector<int>{0} && e.args.owned_vec_sizes == std::vector<int>{3} &&
               e.args.int_args == e.args.owned_int_args.data() && e.args.vec_offsets == e.args.owned_vec_offsets.data() &&
               e.args.vec_sizes == e.args.owned_vec_sizes.data() && !e.args.extra), "timed node has a self-owned tick payload");
        const auto key = std::to_string(static_cast<int>(timing)) + "_p0";
        CHECK(std::ranges::any_of(fullstate.at("skillEffects").at(key).at("effects"), [&](const auto& view) {
            return view.at("effectId") == 1709 && view.at("sourceId") == 1709 && view.at("isExpired") == expired;
        }), "fullstate exposes the actual 1709 node and its expiry at each original timing");
    }
}

bool pink(const BattleEvent& e) {
    return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
           e.damage_kind == static_cast<int>(DamageKind::PERCENT_VALUE);
}

bool healed(const BattleEvent& e) { return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner; }

int damage(const BattleContext& ctx, std::size_t from, int actor, int target, DamageKind kind) {
    int amount = 0;
    const auto& samples = ctx.tape_.samples();
    for (std::size_t i = from; i < samples.size(); ++i) {
        for (const auto& e : samples[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == actor && e.target == target &&
                e.damage_kind == static_cast<int>(kind)) amount += e.amount;
        }
    }
    return amount;
}

int red(const BattleContext& ctx, std::size_t from, int actor) {
    return damage(ctx, from, actor, 1 - actor, DamageKind::NORMAL);
}

void turn(auto& fight, Action own, int own_slot, Action foe, int foe_slot) {
    submit(fight, kOwner, own, own_slot);
    submit(fight, kFoe, foe, foe_slot);
}

void wound(auto& fight) {
    auto& ctx = fight.context();
    const int hp = pet(ctx, kOwner).hp(), pp = pet(ctx, kFoe).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    turn(fight, Action::Skip, 0, Action::SelectSkill, 0);
    fresh_decision(ctx);
    const int loss = red(ctx, from, kFoe);
    CHECK(loss > 0 && pet(ctx, kOwner).hp() == hp - loss && pet(ctx, kOwner).hp() > 0 &&
              pet(ctx, kFoe).skills[0].pp == pp - 1, "real 10037 damage leaves the owner alive with missing HP");
}

void boost(auto& fight) {
    auto& ctx = fight.context();
    const int pp = pet(ctx, kFoe).skills[1].pp;
    turn(fight, Action::Skip, 0, Action::SelectSkill, 1);
    fresh_decision(ctx);
    CHECK(ctx.ability_level(kFoe, 0) == 2 && pet(ctx, kFoe).skills[1].pp == pp - 1,
          "real 20010 gives the target a positive attack stage");
}

int first_cast(Source& fight, int target_hp, bool defeat) {
    auto& ctx = fight.context();
    check_carrier(ctx);
    wound(fight);
    boost(fight);
    CHECK(ctx.plugin_storage.find(kArm) == ctx.plugin_storage.end() && bridges(ctx) == 0 &&
              ctx.abnormal_status_end_round[kFoe][kIce] == 0, "no bridge or status yet");
    const auto from = ctx.tape_.samples().size();
    const int before = pet(ctx, kOwner).hp(), cast_round = ctx.roundCount;
    CHECK(pet(ctx, kFoe).hp() == target_hp && before < kOwnerHp, "real missing HP and the intended real target");
    turn(fight, Action::SelectSkill, 0, Action::SelectSkill, 0);
    if (defeat) {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && !ctx.finish_flag,
              "normal red damage reaches the genuine death replacement choice");
    } else {
        fresh_decision(ctx);
    }
    CHECK(pet(ctx, kOwner).skills[0].pp == 19 && !ctx.crit_happened[kOwner], "the real +3 hit spends one PP and is not critical");
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.state == static_cast<int>(State::BATTLE_FIRST_ATTACK_DAMAGE);
    }), 1, "36573 goes first against the faster target's real priority-zero attack");
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 0;
    }), 1, "636 actually dispels the real boost");
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kIce;
    }), 1, "636 applies its original Icebound anomaly");
    CHECK(ctx.ability_level(kFoe, 0) == 0 && ctx.abnormal_status_end_round[kFoe][kIce] > ctx.roundCount,
          "636's real stage clear and raw Icebound timer are observable at the choice");
    CHECK(arm(ctx) && *arm(ctx) == 1 && ctx.plugin_storage.size() == 1, "D26's nondefault typed arm flag is set by the cast");
    check_bridges(ctx, cast_round, !defeat);
    const int hit = red(ctx, from, kOwner);
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_DEATH && e.actor == kOwner && e.target == kFoe && e.slot == 0;
    }), int(defeat), "only actual defeated-target control records a death");
    CHECK_EQ(count_events(ctx, from, pink), int(!defeat), "1709 only inflicts percent damage while the target actually survives red damage");
    const int actual_heal = defeat ? 0 : kOwnerHp - before;
    CHECK_EQ(pet(ctx, kFoe).hp(), target_hp - hit - (defeat ? 0 : target_hp / 3), "exact real red/pink HP settlement");
    CHECK_EQ(pet(ctx, kOwner).hp(), before + actual_heal, "1709 restores actual missing HP only on survival");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], actual_heal, "real capped heal ledger, or zero on defeat");
    CHECK_EQ(count_events(ctx, from, healed), int(!defeat), "heal event absent for actual red defeat");
    if (!defeat) {
        CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
            return pink(e) && e.amount == target_hp / 3 && e.state == static_cast<int>(kAfter[0]);
        }), 1, "the first bridge inflicts exactly one third of real maximum HP at AFTER_ACTION");
        CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
            return healed(e) && e.amount == actual_heal && e.state == static_cast<int>(kAfter[0]);
        }), 1, "the same bridge restores exactly the available missing HP");
    }
    return actual_heal;
}

void recast(auto& fight, bool frostbite) {
    auto& ctx = fight.context();
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx, kOwner).hp(), target = pet(ctx, kFoe).hp(), pp = pet(ctx, kOwner).skills[0].pp;
    CHECK(hp < kOwnerHp && bridges(ctx) == 0 && ctx.ability_level(kFoe, 0) == 0,
          "the old bridge has physically gone; a real nonlethal re-cast would have room to heal");
    turn(fight, Action::SelectSkill, 0, Action::Skip, 0);
    fresh_decision(ctx);
    CHECK_EQ(count_events(ctx, from, pink), 0, "1709 copied arm flag prevents a second percent-damage bridge");
    CHECK_EQ(count_events(ctx, from, healed), 0, "existing 1709 does not heal again after its bridge expired");
    const int hit = red(ctx, from, kOwner);
    const int self_damage = damage(ctx, from, kFoe, kFoe, DamageKind::TRUE_DMG);
    CHECK_EQ(self_damage, frostbite ? kSurvives / 8 : 0, "636's Icebound thaw leads to separate Frostbite self-damage, not 1709");
    CHECK(hit > 0 && target - hit - self_damage > 0 && pet(ctx, kFoe).hp() == target - hit - self_damage &&
              pet(ctx, kOwner).hp() == hp && pet(ctx, kOwner).skills[0].pp == pp - 1 &&
              ctx.ws.last_heal_amount[kOwner] == 0 && bridges(ctx) == 0 && arm(ctx) && *arm(ctx) == 1,
          "genuine hit does not re-register 1709 or change the arm flag");
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.target == kFoe && e.amount == kIce;
    }), 0, "636 does not apply Icebound without a boost to remove");
}

void test_survivor() {
    Source mother(fixture(), kSeed), direct(fixture(), kSeed);
    const int amount = first_cast(mother, kSurvives, false);
    CHECK(amount > 0 && first_cast(direct, kSurvives, false) == amount, "independent seed and full inputs produce the same nonzero heal");
    const auto& root = mother.context();
    const Snapshot parked(root);
    parked.matches(direct.context(), "independent play reaches the same legal post-heal decision");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    auto& replay = fork->context();
    const auto& other = sibling->context();
    CHECK(pet(replay, kOwner).hp() == kOwnerHp && replay.ws.last_heal_amount[kOwner] == amount &&
              arm(replay) && *arm(replay) == 1, "expect the actual 1709 HP, heal amount, and typed arm immediately after cloning");
    parked.matches(replay, "exact survivor state at clone materialization");
    parked.matches(other, "independent sibling before divergent input");

    turn(*sibling, Action::Skip, 0, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && pet(other, kFoe).hp() == kReserveHp, "real switch chooses a different full-HP target");
    wound(*sibling);
    recast(*sibling, false);
    CHECK(other.seerRobot[kFoe].elfPets[0].hp() == pet(root, kFoe).hp() && pet(other, kFoe).hp() < kReserveHp,
          "divergent recast damages the real reserve only");
    parked.matches(root, "alternate target and damage did not change the source");
    parked.matches(replay, "alternate target and damage did not change the replay");
    const Snapshot alternate(other);
    const auto paired = [&](auto play) {
        const Snapshot prior(direct.context());
        play(*fork);
        prior.matches(direct.context(), "advancing clone does not advance independent straight play");
        parked.matches(root, "advancing clone does not change the saved source");
        alternate.matches(other, "advancing clone does not change the alternate target branch");
        play(direct);
        Snapshot(direct.context()).matches(replay, "exact round-by-round independent replay");
    };
    paired([](auto& f) {
        const int hp = pet(f.context(), kOwner).hp();
        turn(f, Action::Skip, 0, Action::SelectSkill, 0);
        fresh_decision(f.context());
        CHECK_EQ(pet(f.context(), kOwner).hp(), hp, "Icebound prevents a real target attack for this round");
        CHECK_EQ(bridges(f.context()), 0, "the original expired physical nodes are purged during natural round progression");
    });
    paired([](auto& f) {
        wound(f);
        const auto& ctx = f.context();
        CHECK(ctx.abnormal_status_end_round[kFoe][kIce] == 0 &&
                  ctx.abnormal_status_end_round[kFoe][kFrostbite] > ctx.roundCount,
              "the real Icebound timer expires and produces the original derived Frostbite timer");
    });
    paired([](auto& f) { recast(f, true); });
    paired([](auto& f) {
        turn(f, Action::SelectSkill, 1, Action::SelectSkill, 0);
        fresh_decision(f.context());
    });
}

void test_defeat() {
    Source mother(fixture(kDefeated), kSeed), direct(fixture(kDefeated), kSeed);
    CHECK_EQ(first_cast(mother, kDefeated, true), 0, "real defeat control did not heal");
    CHECK_EQ(first_cast(direct, kDefeated, true), 0, "independent real defeat control did not heal");
    auto& root = mother.context();
    const Snapshot parked(root);
    parked.matches(direct.context(), "independently reached the actual death replacement decision");
    std::string error;
    std::unique_ptr<BattleCloneBranch> fork;
    {
        std::lock_guard lock(root.run_mutex);
        fork = BattleClone::owned_at_decision(root, error);
    }
    CHECK(fork, "the genuine death replacement decision (not a synthetic mid-action stop) is cloneable: " << error);
    parked.matches(fork->context(), "active physical nodes and real defeat remain intact at clone materialization");
    const auto from = fork->context().tape_.samples().size();
    submit(*fork, kFoe, Action::ChoosePet, 1);
    fresh_decision(fork->context());
    CHECK(fork->context().on_stage[kFoe] == 1 && pet(fork->context(), kFoe).hp() == kReserveHp &&
              pet(fork->context(), kOwner).hp() == pet(root, kOwner).hp(), "no damage or healing bleeds into death replacement");
    CHECK(count_events(fork->context(), from, pink) == 0 && count_events(fork->context(), from, healed) == 0,
          "no late 1709 settlement on the replacement");
    parked.matches(root, "clone choosing a replacement did not alter the defeated source");
    submit(direct, kFoe, Action::ChoosePet, 1);
    fresh_decision(direct.context());
    Snapshot(direct.context()).matches(fork->context(), "exact replay of the legal replacement");
}

void test_miss() {
    Source fight(fixture(), 5u);
    auto& ctx = fight.context();
    check_carrier(ctx);
    for (int i = 0; i < 4; ++i) {
        turn(fight, Action::Skip, 0, Action::SelectSkill, 2);
        fresh_decision(ctx);
    }
    boost(fight);
    CHECK_EQ(ctx.ability_level(kOwner, 5), -4, "four actual Sand Attacks lowered accuracy; the carrier was not edited");
    const auto from = ctx.tape_.samples().size();
    turn(fight, Action::SelectSkill, 0, Action::Skip, 0);
    fresh_decision(ctx);
    CHECK_EQ(count_events(ctx, from, [](const auto& e) {
        return e.type == EventType::EVENT_SKILL_INVALID && e.actor == kOwner;
    }), 1, "the real non-must-hit carrier can miss at its original accuracy");
    CHECK(pet(ctx, kOwner).skills[0].pp == 19 && !ctx.crit_happened[kOwner] && pet(ctx, kFoe).hp() == kSurvives &&
              ctx.ability_level(kFoe, 0) == 2 && ctx.abnormal_status_end_round[kFoe][kIce] == 0 &&
              ctx.plugin_storage.find(kArm) == ctx.plugin_storage.end() && bridges(ctx) == 0 && red(ctx, from, kOwner) == 0 &&
              count_events(ctx, from, pink) == 0 && count_events(ctx, from, healed) == 0,
          "miss costs PP but neither the real 636 nor the real 1709 HIT clause executes");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_survivor();
    test_defeat();
    test_miss();
}
