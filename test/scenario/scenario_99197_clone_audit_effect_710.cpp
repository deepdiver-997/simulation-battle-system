// Clone audit, not an official-client ruling: the SQLite 27932 [710:4]
// carrier exercises shengguang_monika_skills.cpp. Follow the real Growl
// setup from scenario_99002 and the mixed boost/drop setup from 99013.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kHp = 4000;
constexpr int kWard = 27932, kAgility = 20017, kBasic = 10037, kGrowl = 20002, kDust = 20068;
constexpr int kEffect = 710, kRounds = 4;
constexpr int kAtk = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kDef = static_cast<int>(NumericalPropertyIndex::DEFENSE);
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "ward caster", {kWard, kAgility, kBasic, kBasic, kBasic}, 200, 100, kHp);
    const auto reserve = scenario::make_pet(2, "unwarded reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 150, 100, kHp);
    const auto foe = scenario::make_pet(3, "stat dropper", {kGrowl, kDust, kBasic, kBasic, kBasic}, 100, 100, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_moves(const BattleContext& ctx) {
    // 12-25 包起部分攻击技 DB 基础暴击 0→1/16；ctx 宠物仍走 make_pet 的钉零默认，
    // DB 真值经 db_crit 形参单独核对。
    const auto full = [&](const Skills& move, int id, SkillType type, int power, int accuracy, bool must_hit, int pp,
                          float db_crit = 0.0f) {
        CHECK(move.id == id && move.type == type && move.power == power && move.accuracy == accuracy &&
                  move.must_hit == must_hit && move.priority == 0 && move.maxPP == pp && move.pp == pp &&
                  move.critical_strike_rate == 0 && Skills(id).critical_strike_rate == db_crit &&
                  move.carryEffects.empty(), "use the complete unchanged SQLite skill " << id);
        const auto& selection = move.selection_effects();
        CHECK((selection.size() == 1 && selection.front().effect.id == 0 &&
               selection.front().registerState == State::BATTLE_FIRST_MOVE_RIGHT &&
               selection.front().effect.args.owned_int_args == std::vector{0, 1, 0}),
              "the only selection clause is the unmodified engine base-priority record");
    };
    const auto native = [&](const Skills& move, int effect, std::initializer_list<int> args) {
        const auto& raw = move.rawEffectRecords();
        const auto& e = check_native(move, effect, args);
        CHECK(move.effectBranches().size() == 1 && raw.size() == 1 && raw.front().effect_id == effect &&
                  raw.front().args == std::vector<int>(args) && e.args.owned_vec_offsets.empty() &&
                  e.args.owned_vec_sizes.empty(), "exact original single native clause, not a synthetic or trimmed carrier");
    };
    const auto& own = active(ctx, kOwner).skills;
    const auto& opp = active(ctx, kFoe).skills;
    full(own[0], kWard, SkillType::Attribute, 0, 95, true, 10);
    full(own[1], kAgility, SkillType::Attribute, 0, 100, true, 20);
    full(own[2], kBasic, SkillType::Physical, 60, 100, true, 20, 6.25f);
    full(opp[0], kGrowl, SkillType::Attribute, 0, 100, false, 40);
    full(opp[1], kDust, SkillType::Attribute, 0, 100, false, 30);
    native(own[0], kEffect, {kRounds});
    native(own[1], 4, {kSpeed, 100, 2});
    native(opp[0], 5, {kAtk, 100, -1});
    native(opp[1], 5, {kDef, 100, -1});
    CHECK(own[2].effectBranches().empty() && own[2].rawEffectRecords().empty(), "ordinary hit has no side effect");
}

struct RawState {
    struct Slot {
        int hp = 0;
        std::array<int, 5> pp{};
        bool operator==(const Slot&) const = default;
    };
    std::array<std::array<Slot, 6>, 2> roster{};
    std::array<std::array<int, BattleContext::kAbilityLevelSlotCount>, 2> stages{}, views{};
    decltype(BattleContext::abnormal_status_end_round) timers;
    uint64_t draws;

    explicit RawState(const BattleContext& ctx) : timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {
        for (int side : {kOwner, kFoe}) {
            for (int slot = 0; slot < 6; ++slot) {
                const auto& p = ctx.seerRobot[side].elfPets[slot];
                auto& s = roster[side][slot];
                s.hp = p.hp();
                for (int i = 0; i < 5; ++i) s.pp[i] = p.skills[i].pp;
            }
            for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
                stages[side][i] = ctx.ability_levels[side][i];
                views[side][i] = ctx.ws.view_levels[side][i];
            }
        }
    }
    bool operator==(const RawState&) const = default;
};

struct Proof {
    // Checkpoint compares fullstate (including tickets), all five timed buckets,
    // RNG state and complete tape/sequence, and requires all three typed stores empty.
    Checkpoint checkpoint;
    RawState raw;
    explicit Proof(const BattleContext& ctx) : checkpoint(ctx), raw(ctx) {}
    void matches(const BattleContext& ctx, const char* label) const {
        checkpoint.matches(ctx, label);
        CHECK(RawState(ctx) == raw, label << ": raw roster HP/PP, stage/views, anomaly timers or RNG draw count differ");
    }
};

struct Window { int start, handle; bool operator==(const Window&) const = default; };

void check_window(const BattleContext& ctx, Window w, bool expired = false) {
    const auto& rules = ctx.rule_center_;
    CHECK_EQ(rules.entries().size(), 1u, "one original 710 immunity ticket, no replacement or extra ticket");
    const auto& t = rules.entries().front();
    constexpr int kind = static_cast<int>(ImmunityType::STAT_DROP);
    constexpr int modern = static_cast<int>(ImmunityTier::Modern);
    CHECK(t.category == RuleCategory::IMMUNE && t.subtype == kind && t.target == kOwner &&
              t.source_owner == kOwner && t.source_slot == -1 && t.source_effect_id == kEffect &&
              t.source_id == w.handle && w.handle > 0 && t.immunity_alias == 0 && t.source_valid_id == 0 &&
              t.scope == EffectScope::ON_STAGE && t.tier == modern && !t.soul && t.coverage == coverage_all() &&
              t.anomaly_mask == 0 && !t.condition && !t.pool_mod && !t.anomaly_condition && !t.anomaly_roll &&
              t.register_round == w.start && t.remaining_rounds == kRounds && t.remaining_counts == 0 &&
              ctx.roundCount >= w.start && rules.is_expired(t, ctx.roundCount) == expired,
          "exact original data-only on-stage STAT_DROP source and absolute window (never consumed or refreshed)");
    CHECK(ctx.is_immune(kOwner, ImmunityType::STAT_DROP, State::BATTLE_FIRST_SKILL_EFFECT) == !expired,
          "the retained ticket protects during its window only, even before physical removal");
    const auto displayed = nlohmann::json::parse(ctx.getFullStateJson()).at("ruleTickets");
    const nlohmann::json entry = {
        {"category", static_cast<int>(RuleCategory::IMMUNE)}, {"subtype", kind},
        {"sourceOwner", kOwner}, {"sourceSlot", -1}, {"sourceEffectId", kEffect}, {"target", kOwner},
        {"scope", 0}, {"grantId", w.handle}, {"counts", 0}, {"rounds", kRounds}, {"registerRound", w.start},
        {"expired", expired}, {"soul", false}, {"tier", modern}, {"coverage", coverage_all()},
        {"anomalyMask", 0}, {"conditional", false},
    };
    CHECK(displayed == nlohmann::json::array({entry}), "fullstate identifies the actual 710 window and its exact source");
}

void check_levels(const BattleContext& ctx, int atk, int def, int speed) {
    for (int side : {kOwner, kFoe}) {
        for (int i = 0; i < BattleContext::kAbilityLevelSlotCount; ++i) {
            const int expect = side == kFoe ? 0 : i == kAtk ? atk : i == kDef ? def : i == kSpeed ? speed : 0;
            CHECK_EQ(ctx.ability_levels[side][i], expect, "only the intended stages change");
            CHECK_EQ(ctx.ws.view_levels[side][i], expect, "the raw stage and its view agree");
        }
    }
}

int stat_event(const BattleContext& ctx, std::size_t from, int stat, int delta, int after) {
    return count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == stat &&
               e.level_delta == delta && e.level_after == after;
    });
}

std::size_t play(auto& battle, int own_slot, int foe_slot, int reserve = -1) {
    const auto& ctx = battle.context();
    fresh_decision(ctx);
    const int round = ctx.roundCount, hp = active(ctx, kFoe).hp();
    const auto before = RawState(ctx);
    auto expected_roster = before.roster;
    std::array<int, 2> used{-1, -1};
    for (const auto [side, slot] : {std::pair{kOwner, own_slot}, std::pair{kFoe, foe_slot}}) {
        if (slot < 0) continue;
        used[side] = active(ctx, side).skills[slot].id;
        CHECK(--expected_roster[side][ctx.on_stage[side]].pp[slot] >= 0, "cast uses existing finite PP");
    }
    auto rng = ctx.rng();
    const auto from = ctx.tape_.samples().size();
    submit(battle, kOwner, reserve >= 0 ? Action::ChoosePet : own_slot < 0 ? Action::Skip : Action::SelectSkill,
           reserve >= 0 ? reserve : std::max(0, own_slot));
    submit(battle, kFoe, foe_slot < 0 ? Action::Skip : Action::SelectSkill, std::max(0, foe_slot));
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "a whole real round advanced to a fresh decision");
    for (int side : {kOwner, kFoe}) {
        if (used[side] < 0) continue;
        CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
            return e.type == EventType::EVENT_SKILL_USED && e.actor == side && e.skill_id == used[side];
        }), 1, "the complete original selected move really executed");
        CHECK(ctx.ws.skill_exec_result[side] == SkillExecResult::HIT, "the actual used move hit, rather than missing or being invalidated");
    }
    if (used[kOwner] == kBasic) {
        const int red = hp - active(ctx, kFoe).hp();
        CHECK(red > 0 && red == ctx.ws.raw_attack_damage[kOwner], "ordinary red damage reached the actual foe HP");
        expected_roster[kFoe][ctx.on_stage[kFoe]].hp -= red;
        rng.next();  // The must-hit, zero-crit ordinary hit samples only damage variance.
    }
    if (foe_slot >= 0) rng.next(); // Real non-must-hit 100% accuracy, no draw for the 100% effect 5.
    const RawState after(ctx);
    CHECK(after.roster == expected_roster && after.timers == before.timers, "exact roster HP/PP and raw status timers reconcile");
    CHECK(ctx.rng().state() == rng.state() && after.draws == rng.draw_count(),
          "no RNG draw for 27932's printed 95% accuracy or its unconditional ward; real Growl/Dust and damage draws are preserved");
    return from;
}

Window prepare(Source& source, bool weakened) {
    const auto& ctx = source.context();
    check_moves(ctx);
    CHECK(ctx.rule_center_.empty(), "no test-injected starting tickets");
    const auto first = play(source, 1, weakened ? 0 : -1);
    check_levels(ctx, weakened ? -1 : 0, 0, 2);
    CHECK_EQ(stat_event(ctx, first, kSpeed, 2, 2), 1, "original Agility really raised Speed");
    CHECK_EQ(stat_event(ctx, first, kAtk, -1, -1), int(weakened), "original Growl really lowered Attack");
    const auto second = play(source, -1, weakened ? 1 : -1);
    check_levels(ctx, weakened ? -1 : 0, weakened ? -1 : 0, 2);
    CHECK_EQ(stat_event(ctx, second, kDef, -1, -1), int(weakened), "original Dust really lowered Defense");
    CHECK(ctx.rule_center_.empty(), "only the eventual real 710 cast may create the ticket");

    const int start = ctx.roundCount;
    const auto cast = play(source, 0, 0);
    check_levels(ctx, weakened ? 0 : -1, 0, 2);
    CHECK_EQ(stat_event(ctx, cast, kAtk, 1, 0), int(weakened), "710 emits the actual Attack clear only when it removes a drop");
    CHECK_EQ(stat_event(ctx, cast, kDef, 1, 0), int(weakened), "710 emits the actual Defense clear only when it removes a drop");
    CHECK_EQ(stat_event(ctx, cast, kAtk, -1, -1), int(!weakened), "same-round Growl lands only if the actual clear failed to grant a ward");
    if (!weakened) {
        CHECK(ctx.rule_center_.empty(), "real 27932 at Speed +2 with no negative stages cannot produce a grant");
        return {start, 0};
    }
    CHECK_EQ(ctx.rule_center_.entries().size(), 1u, "successful real 710 grant");
    const Window w{start, ctx.rule_center_.entries().front().source_id};
    check_window(ctx, w);
    return w;
}

void switch_probe(BattleCloneBranch& sibling) {
    const auto& ctx = sibling.context();
    for (const int next : {1, 0}) {
        const auto from = play(sibling, -1, 0, next);
        CHECK(ctx.on_stage[kOwner] == next && ctx.rule_center_.empty(), "an active switch removes the on-stage ticket; returning does not restore it");
        CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
            return e.type == EventType::EVENT_SWAP && e.actor == kOwner && e.switch_cause == static_cast<int>(SwitchCause::ACTIVE);
        }), 1, "a genuine active swap happened in this branch");
        CHECK_EQ(stat_event(ctx, from, kAtk, -1, -1), 1, "real Growl debuffs both the unwarded reserve and the returning former holder");
        check_levels(ctx, -1, 0, 0);
    }
}

struct Step { int own, foe, atk, def; bool blocked; };
constexpr std::array continuation{
    Step{0, 0, 0, 0, true},   // no-op 27932 inside the window must not create or refresh it
    Step{2, 1, 0, 0, true},   // real Dust still cannot lower Defense
    Step{2, 0, 0, 0, true},   // final protected round; next decision retains an expired ticket
    Step{2, 1, 0, -1, false}, // first unprotected round; Dust lands before the end-of-round cleanup
    Step{2, 0, -1, -1, false},
};

void pressure(auto& battle, Window w, const Step& step) {
    const auto& ctx = battle.context();
    const int stat = step.foe == 0 ? kAtk : kDef;
    const int after = step.foe == 0 ? step.atk : step.def;
    const auto from = play(battle, step.own, step.foe);
    // Deliberately before ticket/state equality: a clone-only loss must be caught
    // by the actual negative-stage outcome of the next real, landed enemy skill.
    CHECK_EQ(ctx.ability_levels[kOwner][stat], after,
             "710_STAT_DROP_OUTCOME: the real hostile stat change lands only outside the original 710 window");
    CHECK_EQ(stat_event(ctx, from, stat, -1, after), int(!step.blocked), "the real drop event agrees with the persisted stage");
    check_levels(ctx, step.atk, step.def, 2);
    const int expires = w.start + kRounds;
    if (ctx.roundCount <= expires) check_window(ctx, w, ctx.roundCount == expires);
    else CHECK(ctx.rule_center_.empty(), "the expired ticket is physically removed by the end of the first unprotected round");
}

void test_710() {
    const auto team = fixture();
    Source clean(team, kSeed), mother(team, kSeed), direct(team, kSeed);
    const auto none = prepare(clean, false);
    const auto window = prepare(mother, true);
    CHECK(window == prepare(direct, true) && none.start == window.start && none.handle == 0,
          "same-round clean contrast and independent same-seed successful preparation");
    const auto& root = mother.context();
    const Proof parked(root), no_clear(clean.context());
    parked.matches(direct.context(), "independent same-seed play at untouched post-clear decision");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    const auto& replay = fork->context();
    for (const auto* branch : {&replay, &std::as_const(sibling->context())}) {
        check_window(*branch, window);
        parked.matches(*branch, "actual live 710 and full battle state at natural clone admission");
    }
    std::cout << "[710] clean cast: no grant, Growl Attack=-1; real clear: Attack/Defense -1 -> 0, Speed +2 retained\n"
              << "[710] clone round=" << replay.roundCount << " source=710 owner/target=0 slot=-1 handle=" << window.handle
              << " ON_STAGE STAT_DROP register=" << window.start << " duration=" << kRounds
              << " counts=0 expires=" << window.start + kRounds << " RNG draws=" << replay.rng().draw_count() << std::endl;
    switch_probe(*sibling);
    parked.matches(root, "switching did not affect the parked mother");
    parked.matches(direct.context(), "switching did not affect independent straight play");
    parked.matches(replay, "switching and returning did not affect the copied live ward");
    no_clear.matches(clean.context(), "switching did not touch the clean contrast");
    const Proof switched(sibling->context());
    std::cout << "[710] sibling swapped out and back: no inherited or restored ward; Growl landed each time" << std::endl;

    for (const auto& step : continuation) {
        const int round = replay.roundCount;
        const Proof before(direct.context());
        pressure(*fork, window, step);
        before.matches(direct.context(), "advancing replay cannot advance independent straight play");
        parked.matches(root, "using or expiring the copied ward cannot change the source");
        switched.matches(sibling->context(), "replay cannot advance the switched sibling");
        no_clear.matches(clean.context(), "replay cannot advance the clean contrast");
        pressure(direct, window, step);
        Proof(direct.context()).matches(replay, "real action continuation: exact stage, HP/PP, rule, status, buckets, stores, RNG and tape");
        std::cout << "[710] action round=" << round << " foe_move=" << active(replay, kFoe).skills[step.foe].id
                  << " blocked=" << step.blocked << " atk=" << step.atk << " def=" << step.def
                  << " next_tickets=" << replay.rule_center_.size()
                  << " next_expired=" << (!replay.rule_center_.empty() &&
                       replay.rule_center_.is_expired(replay.rule_center_.entries().front(), replay.roundCount))
                  << " owner_hp=" << active(replay, kOwner).hp()
                  << " foe_hp=" << active(replay, kFoe).hp() << " ward_pp=" << active(replay, kOwner).skills[0].pp
                  << " foe_move_pp=" << active(replay, kFoe).skills[step.foe].pp
                  << " RNG draws=" << replay.rng().draw_count() << " tape=" << replay.tape_.samples().size() << std::endl;
    }
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_710();
}
