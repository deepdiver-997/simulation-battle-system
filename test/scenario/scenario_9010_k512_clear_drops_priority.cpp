// K512 · T9010–T9019：1166，四个真实载体完整链，不替换被测效果、不修改数据库。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets ，双表切片见 T9010。
// 正式成功门：clear_stat_drops 的实际返回值；STAT_DROP_LOCK 拦清弱，普通免弱/护强不拦。
// 〔源: src/primitives/battle_primitives.cpp:1638-1659〕
// 窗界/先制桥：下一回合起、持续 N 回合；FMR 清零后计算，而非 ROUND_START 写后丢失。
// 〔源: include/fsm/battleContext.h:929-939〕 〔源: src/fsm/battleFsm.cpp:1891-1898〕
// 同源覆盖、断回合及换宠是现有 ON_STAGE 桶契约的回归，不声称新增官方实测裁定。
// 〔源: include/effects/timed_bucket.h:38-45〕 〔源: include/effects/timed_bucket.h:59-82〕
// 〔源: include/effects/timed_bucket.h:95-114〕 〔源: include/effects/continuousEffect.h:30-41〕
// 1166 无特殊路由/失效豁免，沿普通 HIT 分支；失效夹具走正式票及真实行动门。
// 〔源: src/entities/skills.cpp:193-195〕 〔源: src/entities/skills.cpp:1093-1105〕
// 显示断言读完整 JSON 的窗口/票/四参，不靠全文子串巧合；tick 载荷保留模板参数。
// 〔源: src/fsm/battleContext.cpp:1915-1942〕

#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <entities/pet_factory.h>
#include <nlohmann/json.hpp>
#include <primitives/battle_primitives.h>
#include "scenario_harness.h"

using namespace scenario;
namespace {
using Action = BattleFsm::ActionType;
using Json = nlohmann::json;
using Levels = std::array<int, 6>;
constexpr int kPure = 34037;
constexpr int kOne = 30695;
constexpr int kAttribute = 28737;
constexpr int kFast = 30828;
constexpr Levels kZero{0, 0, 0, 0, 0, 0};
constexpr Levels kNegative{-1, -2, -3, -4, -5, -6};
constexpr Levels kMixed{-2, 3, -1, 2, -2, 6};
constexpr Levels kMixedClean{0, 3, 0, 2, 0, 6};

ElfPet pet(int move, int speed, bool opponent = false) {
    // 对手 10630 是真实 pri=3、无效果的纯攻击，用于与 30828 同优先级比较速度。
    const std::array<int, 5> skills = opponent
        ? std::array<int, 5>{move, 10004, 10630, kPure, kOne}
        : std::array<int, 5>{move, 10004, 20004, kPure, kOne};
    auto p = make_pet(1, "K512", skills, speed, 80, 20000);
    for (auto& skill : p.skills) {
        skill.must_hit = true;
        skill.accuracy = 100;
        skill.critical_strike_rate = 0;
        skill.pp = 100;
    }
    return p;
}

struct Fight {
    int owner;
    std::vector<BattleEvent> events;
    std::unique_ptr<ScenarioBattle> b;
    Fight(int side = 0, bool first = false, int move = kPure, int foe_move = 10004)
        : owner(side) {
        auto p = pet(move, first ? 600 : 60);
        auto q = pet(foe_move, first ? 60 : 600, true);
        b = std::make_unique<ScenarioBattle>(make_party(side == 0 ? p : q),
                                              make_party(side == 0 ? q : p));
        b->start();
        ctx().event_center_.set_delivery_sink(&events);
    }
    BattleContext& ctx() { return b->ctx(); }
};

void reach(Fight& f, State target) {
    for (int i = 0; i < 100 && f.b->state() != target && f.b->state() != State::FINISHED; ++i)
        f.b->step();
    CHECK(f.b->state() == target, "bounded FSM reaches requested state");
}
void choose(Fight& f, int own_slot, int foe_slot = 1) {
    f.events.clear();
    const std::array<int, 2> slots = f.owner == 0 ? std::array<int, 2>{own_slot, foe_slot}
                                                 : std::array<int, 2>{foe_slot, own_slot};
    f.ctx().debug_step_mode = true;
    for (int side : {0, 1})
        f.b->submit_operation(side, slots[side] < 0 ? Action::NONE : Action::SELECT_SKILL,
                               std::max(0, slots[side]));
    f.ctx().debug_step_mode = false;
    reach(f, State::BATTLE_FIRST_MOVE_RIGHT);
    f.b->step();
}
void finish(Fight& f) {
    const int before = f.ctx().roundCount;
    f.b->drive();
    CHECK_EQ(f.ctx().roundCount, before + 1, "one real FSM round, no unbounded loop");
}
void priority(Fight& f, int own, int foe = 0, int first_side = -1) {
    CHECK_EQ(f.ctx().ws.preemptive_level[f.owner], own, "exact owner priority after FMR");
    CHECK_EQ(f.ctx().ws.preemptive_level[1 - f.owner], foe, "no priority leaks to opponent");
    if (first_side >= 0)
        CHECK_EQ(f.ctx().preemptive_right, first_side == 0 ? PreemptiveRight::SEER_ROBOT_1
                                                          : PreemptiveRight::SEER_ROBOT_2,
                 "real first mover agrees with priority then speed");
}
void levels(Fight& f, int side, const Levels& want) {
    for (int i = 0; i < 6; ++i) {
        CHECK_EQ(f.ctx().ability_levels[side][i], want[i], "body six-slot level snapshot");
        CHECK_EQ(f.ctx().ws.view_levels[side][i], want[i], "view synchronized by formal primitive");
    }
}
void set_levels(Fight& f, int side, const Levels& want) {
    for (int i = 0; i < 6; ++i) {
        const int delta = want[i] - f.ctx().ability_levels[side][i];
        if (delta != 0) REQUIRE(stat_change(&f.ctx(), side, i, delta) == StatChangeResult::SUCCESS);
    }
}
Json state(Fight& f) { return Json::parse(f.b->dump()); }
void window(Fight& f, int side, int count, int start = -1, int rounds = 0, int bonus = 0) {
    const auto full = state(f);
    int found = 0;
    for (const auto& bucket : full.at("skillEffects")) {
        for (const auto& e : bucket.at("effects")) {
            if (e.at("effectId") != 1166 || e.at("owner") != side || e.at("actionOneShot") == true
                || e.at("isExpired") == true || e.at("invalidated") == true) continue;
            ++found;
            CHECK(bucket.at("state") == static_cast<int>(State::BATTLE_FIRST_MOVE_RIGHT),
                  "1166 has only a FIRST_MOVE_RIGHT window");
            CHECK(e.at("sourceId") == 1166 && e.at("scope") == 0, "own ON_STAGE dedup identity");
            CHECK(e.at("isRoundEffect") == true && e.at("once") == false, "round window, not count ticket");
            if (start >= 0) {
                CHECK(e.at("registeredRound") == start, "NextRounds exact start");
                CHECK(e.at("duration") == rounds, "exact official duration");
                CHECK(e.at("args") == Json::array({side, 1 - side, rounds, bonus}),
                      "fullstate preserves both original template parameters");
            }
        }
    }
    CHECK_EQ(found, count, "fullstate active 1166 windows, no duplicate/stale window");
    for (const auto& ticket : full.at("ruleTickets"))
        CHECK(ticket.at("sourceEffectId") != 1166, "1166 must not invent a rule ticket");
}
void resolve_own_effect(Fight& f) {
    const auto st = f.ctx().is_second_mover(f.owner) ? State::BATTLE_SECOND_SKILL_EFFECT
                                                    : State::BATTLE_FIRST_SKILL_EFFECT;
    reach(f, st);
    f.b->step();
}
void arm(Fight& f, int move = kPure, int slot = 0) {
    set_levels(f, f.owner, kNegative);
    const int round = f.ctx().roundCount;
    choose(f, slot, move == kFast ? 2 : 1);
    const int own_before = f.ctx().ws.preemptive_level[f.owner];
    const int foe_before = f.ctx().ws.preemptive_level[1 - f.owner];
    resolve_own_effect(f);
    levels(f, f.owner, kZero);
    priority(f, own_before, foe_before);
    window(f, f.owner, 1, round + 1, move == kOne ? 1 : 2, move == kOne ? 3 : 2);
    finish(f);
}
int protect(Fight& f, ImmunityType type, int side, int rounds = 8) {
    return f.ctx().grant_immunity(side, type, coverage_all(), 0, rounds, 0, false,
                                  EffectScope::ON_STAGE, 0, 1684);
}
int red(Fight& f) {
    int amount = 0;
    for (const auto& e : f.events)
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == f.owner && e.target == 1 - f.owner
            && e.damage_kind == static_cast<int>(DamageKind::NORMAL)) amount += e.amount;
    return amount;
}
void swap(Fight& f, int side, int slot) {
    const int round = f.ctx().roundCount;
    f.events.clear();
    f.b->submit_operation(side, Action::CHOOSE_PET, slot);
    f.b->submit_operation(1 - side, Action::SELECT_SKILL, 1);
    f.b->drive();
    CHECK_EQ(f.ctx().roundCount, round + 1, "bounded real switch round");
    CHECK_EQ(f.ctx().on_stage[side], slot, "real switch changed active slot");
}

void t9010() {
    using Chain = std::vector<std::pair<int, std::vector<int>>>;
    const std::vector<std::pair<int, Chain>> expected{
        {28737, {{191, {4}}, {1166, {2, 2}}, {1239, {1, 2}}, {817, {3}}}},
        {30695, {{1166, {1, 3}}, {943, {25}}}},
        {30828, {{889, {15}}, {1166, {2, 2}}}},
        {34037, {{1166, {2, 2}}}}
    };
    auto& repo = official_data::OfficialDataStore::instance().repository();
    for (const auto& [move, chain] : expected) {
        const auto actual = repo.load_skill_effects(move);
        CHECK_EQ(actual.size(), chain.size(), "real full chain length");
        for (std::size_t i = 0; i < chain.size(); ++i) {
            CHECK_EQ(actual[i].effect_id, chain[i].first, "real full chain order");
            CHECK(actual[i].args == chain[i].second, "dual-table parameter slice, zero leftovers");
        }
        for (int side : {0, 1}) for (bool first : {false, true}) {
            Fight f(side, first, move);
            const Levels other{2, -1, 0, 1, 0, -2};
            set_levels(f, side, kNegative); set_levels(f, 1 - side, other);
            choose(f, 0, move == kFast ? 2 : 1);
            priority(f, move == kFast ? 3 : 0, move == kFast ? 3 : 0, first ? side : 1 - side);
            resolve_own_effect(f);
            levels(f, side, kZero); levels(f, 1 - side, other);
            priority(f, move == kFast ? 3 : 0, move == kFast ? 3 : 0);
            window(f, side, 1, 1, move == kOne ? 1 : 2, move == kOne ? 3 : 2);
            finish(f);
            // pri=3 载体继续选同一技能，把基值固定为3；1166 窗贡献必须精确为2。
            choose(f, move == kFast ? 0 : 1, move == kFast ? 2 : 1);
            priority(f, move == kFast ? 5 : (move == kOne ? 3 : 2), move == kFast ? 3 : 0, side);
            finish(f);
        }
    }
}

void t9011() {
    for (int side : {0, 1}) {
        Fight mixed(side);
        set_levels(mixed, side, kMixed); choose(mixed, 0); resolve_own_effect(mixed);
        levels(mixed, side, kMixedClean); window(mixed, side, 1, 1, 2, 2); finish(mixed);
        for (int slot = 0; slot < 6; ++slot) {
            Fight f(side);
            Levels before{1, 2, 3, 4, 5, 6}; before[slot] = -6;
            auto after = before; after[slot] = 0;
            set_levels(f, side, before); choose(f, 0); resolve_own_effect(f);
            levels(f, side, after); window(f, side, 1, 1, 2, 2); finish(f);
            choose(f, 1); priority(f, 2); finish(f);
        }
    }
}

void t9012() {
    for (int side : {0, 1}) for (int move : {kAttribute, kOne, kFast, kPure}) {
        for (bool boosted : {false, true}) {
            Fight f(side, false, move);
            const Levels self = boosted ? Levels{1, 2, 3, 4, 5, 6} : kZero;
            set_levels(f, side, self); set_levels(f, 1 - side, kNegative);
            choose(f, 0, move == kFast ? 2 : 1); resolve_own_effect(f);
            levels(f, side, self); levels(f, 1 - side, kNegative); window(f, side, 0); finish(f);
            choose(f, move == kFast ? 0 : 1, move == kFast ? 2 : 1);
            priority(f, move == kFast ? 3 : 0, move == kFast ? 3 : 0); finish(f);
            // 每个独立场景含阳性对照，摘除实现必须真红，不能只靠不触发断言过门。
            arm(f, move);
        }
    }
}

void t9013() {
    for (int side : {0, 1}) {
        Fight f(side);
        set_levels(f, side, kMixed);
        const int handle = protect(f, ImmunityType::STAT_DROP_LOCK, side);
        CHECK(handle > 0, "formal drop-lock ticket installed");
        bool shown = false;
        const auto locked_state = state(f);
        for (const auto& t : locked_state.at("ruleTickets"))
            if (t.at("subtype") == static_cast<int>(ImmunityType::STAT_DROP_LOCK) && t.at("target") == side)
                shown = true;
        CHECK(shown, "fullstate displays the actual blocking ticket");
        choose(f, 0); resolve_own_effect(f);
        levels(f, side, kMixed); window(f, side, 0); finish(f);
        choose(f, 1); priority(f, 0); finish(f);
        f.ctx().revoke_immunity(side, handle);
        choose(f, 0); resolve_own_effect(f);
        levels(f, side, kMixedClean); window(f, side, 1, 3, 2, 2); finish(f);
        Fight harmless(side);
        set_levels(harmless, side, kMixed);
        protect(harmless, ImmunityType::STAT_CLEAR, side);
        protect(harmless, ImmunityType::STAT_DROP, side);
        choose(harmless, 0); resolve_own_effect(harmless);
        levels(harmless, side, kMixedClean); window(harmless, side, 1, 1, 2, 2); finish(harmless);
    }
}

void t9014() {
    for (int move : {kPure, kOne}) for (int side : {0, 1}) for (bool first : {false, true}) {
        Fight f(side, first, move); arm(f, move);
        const int rounds = move == kOne ? 1 : 2, bonus = move == kOne ? 3 : 2;
        for (int i = 0; i < rounds; ++i) {
            window(f, side, 1, 1, rounds, bonus);
            choose(f, i == 0 ? 2 : 1); // 属性技也享先制，不擅自加“攻击技能”限制。
            priority(f, bonus, 0, side); finish(f);
        }
        window(f, side, 0);
        choose(f, 1); priority(f, 0, 0, first ? side : 1 - side); finish(f);
    }
    for (int side : {0, 1}) {
        Fight f(side); arm(f);
        choose(f, -1); finish(f); // 日历窗照常走，不把 NONE 改成未消费次数。
        choose(f, 1); priority(f, 2, 0, side); finish(f);
        choose(f, 1); priority(f, 0, 0, 1 - side); finish(f);
    }
}

void t9015() {
    for (int side : {0, 1}) {
        Fight f(side); arm(f);
        // 重新真实清掉新弱化，既有同源键覆盖而非叠加；本轮已判先制不额外再加。
        set_levels(f, side, Levels{-1, 0, 0, 0, 0, 0});
        choose(f, 3); priority(f, 2); resolve_own_effect(f);
        levels(f, side, kZero); priority(f, 2); window(f, side, 1, 2, 2, 2); finish(f);
        choose(f, 3); priority(f, 2); resolve_own_effect(f);
        window(f, side, 1, 2, 2, 2); finish(f); // 无新弱化不刷新。
        choose(f, 1); priority(f, 2); finish(f);
        choose(f, 1); priority(f, 0); finish(f);

        Fight shorter(side); arm(shorter);
        set_levels(shorter, side, Levels{0, -1, 0, 0, 0, 0});
        choose(shorter, 4); priority(shorter, 2); resolve_own_effect(shorter);
        window(shorter, side, 1, 2, 1, 3); finish(shorter);
        choose(shorter, 1); priority(shorter, 3); finish(shorter);
        choose(shorter, 1); priority(shorter, 0); finish(shorter);

        Fight blocked(side); arm(blocked);
        set_levels(blocked, side, Levels{-1, 0, 0, 0, 0, 0});
        protect(blocked, ImmunityType::STAT_DROP_LOCK, side);
        choose(blocked, 4); resolve_own_effect(blocked);
        window(blocked, side, 1, 1, 2, 2); finish(blocked); // 清弱失败不改旧窗。
        choose(blocked, 1); priority(blocked, 2); finish(blocked);
        choose(blocked, 1); priority(blocked, 0); finish(blocked);
    }
}

void t9016() {
    for (int side : {0, 1}) {
        Fight owner_switch(side); arm(owner_switch);
        swap(owner_switch, side, 1);
        window(owner_switch, side, 0); // 此时原窗尚未自然到期，确实由离场清掉。
        swap(owner_switch, side, 0);
        choose(owner_switch, 1); priority(owner_switch, 0); finish(owner_switch);
        arm(owner_switch);
        Fight foe_switch(side); arm(foe_switch);
        swap(foe_switch, 1 - side, 1);
        window(foe_switch, side, 1, 1, 2, 2); // 对手离场不清持有者的窗口。
        choose(foe_switch, 1); priority(foe_switch, 2, 0, side); finish(foe_switch);
        choose(foe_switch, 1); priority(foe_switch, 0); finish(foe_switch);
    }
}

void t9017() {
    for (int side : {0, 1}) {
        Fight f(side, false, kPure, kFast); arm(f);
        // 889 真实完整载体先制3，在当前先制2已参与比较后断窗；下一轮不能再加。
        choose(f, 1, 0); priority(f, 2, 3, 1 - side); finish(f);
        window(f, side, 0);
        choose(f, 1, 0); priority(f, 0, 3); finish(f);
        Fight unrelated(side); arm(unrelated);
        (void)break_round_effects(&unrelated.ctx(), 1 - side);
        window(unrelated, side, 1, 1, 2, 2);
        choose(unrelated, 1); priority(unrelated, 2); finish(unrelated);
        Fight immune(side); arm(immune);
        protect(immune, ImmunityType::BREAK, side);
        (void)break_round_effects(&immune.ctx(), side);
        window(immune, side, 1, 1, 2, 2);
        choose(immune, 1); priority(immune, 2); finish(immune);
        Fight pending(side); arm(pending);
        (void)break_round_effects(&pending.ctx(), side);
        window(pending, side, 0); // 尚未执行第一次 tick 的窗口也可被断。
        choose(pending, 1); priority(pending, 0); finish(pending);
    }
}

void t9018() {
    for (int side : {0, 1}) for (int move : {kPure, kAttribute}) for (int mode = 0; mode < 5; ++mode) {
        Fight f(side, false, move);
        set_levels(f, side, kMixed);
        if (mode == 0) { f.b->pet(side).skills[0].must_hit = false; f.b->pet(side).skills[0].accuracy = 0; }
        if (mode == 1) REQUIRE(seal_skill(&f.ctx(), 1 - side, side, 695, true, true, 1) > 0);
        if (mode == 2 || mode == 3)
            hit_effect_invalid(&f.ctx(), 1 - side, mode == 2 ? HitInvalidMode::kEffectsOnly : HitInvalidMode::kFullNull,
                                1, move == kAttribute, 695);
        if (mode == 4)
            REQUIRE(apply_anomaly_raw(&f.ctx(), side, 6, 4, side) == ApplyAnomalyResult::SUCCESS);
        const int seq_before = f.ctx().skill_use_seq[side];
        choose(f, 0, mode == 4 ? -1 : 1); finish(f); // 控制负测不让对手先打醒睡眠。
        if (mode == 4) CHECK_EQ(f.ctx().skill_use_seq[side], seq_before, "controlled skill never executed");
        levels(f, side, kMixed); window(f, side, 0);
        if (mode == 2 && move == kPure) CHECK(red(f) > 0, "effects-only invalid keeps real red damage");
        else CHECK_EQ(red(f), 0, "miss/seal/full-null/control has no red damage; attribute never has red");
        choose(f, 1); priority(f, 0); finish(f);
        Fight positive(side, false, move); arm(positive, move);
    }
}

void t9019() {
    for (int side : {0, 1}) {
        Fight f(side, false, kOne); arm(f, kOne);
        window(f, side, 1, 1, 1, 3);
        choose(f, 1); priority(f, 3); window(f, side, 1, 1, 1, 3); finish(f);
        window(f, side, 0);
        CHECK(f.ctx().plugin_storage.empty(), "1166 adds no private battle storage");
    }
    for (bool first : {false, true}) {
        Fight f(0, first, kPure, kOne);
        set_levels(f, 0, kMixed); set_levels(f, 1, kNegative);
        choose(f, 0, 0); finish(f);
        levels(f, 0, kMixedClean); levels(f, 1, kZero);
        window(f, 0, 1, 1, 2, 2); window(f, 1, 1, 1, 1, 3);
        choose(f, 1, 1); priority(f, 2, 3, 1); finish(f);
        window(f, 1, 0); window(f, 0, 1, 1, 2, 2);
        choose(f, 1, 1); priority(f, 2, 0, 0); finish(f);
        window(f, 0, 0); window(f, 1, 0);
        choose(f, 1, 1); priority(f, 0, 0); finish(f);
    }
}
}  // namespace

int main(int argc, char** argv) {
    if (!PetFactory::initialize_runtime_data()) return 1;
    sbs_srand(512);
    const std::array<std::pair<int, void (*)()>, 10> cases{{
        {9010, &t9010}, {9011, &t9011}, {9012, &t9012}, {9013, &t9013}, {9014, &t9014},
        {9015, &t9015}, {9016, &t9016}, {9017, &t9017}, {9018, &t9018}, {9019, &t9019}
    }};
    const int selected = argc == 2 ? std::atoi(argv[1]) : 0;
    CHECK(selected == 0 || (selected >= 9010 && selected <= 9019), "valid standalone MUT case number");
    for (const auto& [id, run] : cases) {
        if (selected != 0 && selected != id) continue;
        std::cout << "[T" << id << "] BEGIN" << std::endl;
        run();
        std::cout << "[T" << id << "] PASS" << std::endl;
    }
    std::cout << "scenario_9010_k512_clear_drops_priority PASS" << std::endl;
    return 0;
}
