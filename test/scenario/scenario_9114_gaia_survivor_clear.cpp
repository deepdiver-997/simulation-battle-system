// J342：1147「未击败对手则消除对手能力提升状态」；依据 DB 模板、1963 同族行尾口径。
// 主载体战·盖世破元（38539）测原装链；鲜红战衣（31130）是纯 1147，供实战克隆。
// 鲜红战衣载体图鉴：https://news.4399.com/gonglue/seer/tujian/778724.htm

#include <algorithm>
#include <array>
#include <tuple>

#include <entities/pet_factory.h>
#include <fsm/local_battle_control.h>
#include <primitives/battle_primitives.h>

#include "scenario_harness.h"

namespace {

using scenario::make_party;
using scenario::make_pet;
using scenario::ScenarioBattle;
using Action = BattleFsm::ActionType;

constexpr int kClear = 1147;
constexpr int kGaia = 38539;
constexpr int kPure = 31130;
constexpr int kPlain = 10001;
constexpr int kDance = 20010;
constexpr int kHp = 8000;

ElfPet pet(int id, int move, int speed, int atk = 1, int hp = kHp) {
    auto p = make_pet(id, "未击败消强", {move, kDance, kPlain, kPlain, kPlain}, speed, atk, hp);
    for (auto& skill : p.skills) skill.must_hit = true;
    scenario::set_crit_sixteenths(p, 0);
    return p;
}

void check_slices() {
    for (int move : {30548, kPure, 36584, 38312, kGaia}) {
        const Skills skill(move);
        const auto& records = skill.rawEffectRecords();
        const auto row = std::find_if(records.begin(), records.end(), [](const auto& e) {
            return e.effect_id == kClear;
        });
        REQUIRE(row != records.end());
        CHECK(row->args.empty(), "1147 为零参；真实载体 " + std::to_string(move));
    }
}

void slot_round(ScenarioBattle& b, Action foe = Action::NONE) {
    b.submit_operation(0, Action::SELECT_SKILL, 0);
    b.submit_operation(1, foe, 0);
    b.drive();
}

void seed_levels(BattleContext& ctx) {
    (void)stat_change(&ctx, 1, 0, 2);
    (void)stat_change(&ctx, 1, 2, 3);
    (void)stat_change(&ctx, 1, 3, -2);
}

int count_removals(const BattleContext& ctx, State expected_phase = State::FINISHED) {
    int count = 0;
    for (const auto& sample : ctx.tape_.samples()) {
        for (const auto& ev : sample.events) {
            if (ev.type == EventType::EVENT_STAT_REMOVED && ev.actor == 0 && ev.target == 1) {
                if (expected_phase != State::FINISHED) {
                    CHECK_EQ(ev.state, static_cast<int>(expected_phase), "对原目标的消强发生在本次行动后");
                    CHECK_EQ(ev.amount, 2, "同次只消两项正等级");
                }
                ++count;
            }
        }
    }
    return count;
}

void check_live_target(bool second) {
    auto foe = pet(2, second ? 36245 : kPlain, 100);
    if (second) {
        // 超限连爪保留真实的 +4 基础先制；去掉连击词条，避免引入与消强无关的计算。
        foe.skills[0].with_forked_body([](SharedSkillBody& body) {
            for (auto& [branch, nodes] : body.effectBranches) {
                std::erase_if(nodes, [](const SkillEffectNode& node) {
                    return !Skills::is_base_priority_effect(node.effect);
                });
            }
        });
    }
    ScenarioBattle b(make_party(pet(4947, kGaia, 300)), make_party(foe));
    auto& ctx = b.ctx();
    ctx.enable_tape(true);
    b.start();
    seed_levels(ctx);
    slot_round(b, Action::SELECT_SKILL);
    CHECK(b.pet(1).hp() > 0 && b.pet(1).hp() < kHp, "完整真实载体造成红伤但未击败");
    CHECK_EQ(ctx.ability_levels[1][0], 0, "未击败消对方攻击强化");
    CHECK_EQ(ctx.ability_levels[1][2], 0, "未击败消对方防御强化");
    CHECK_EQ(ctx.ability_levels[1][3], -2, "不动弱化");
    CHECK_EQ(count_removals(ctx, second ? State::BATTLE_SECOND_AFTER_ACTION : State::BATTLE_FIRST_AFTER_ACTION),
             1, "先手或后手只消强一次");
}

void check_other_outcomes() {
    {
        ScenarioBattle b(make_party(pet(4947, kGaia, 300)), make_party(pet(2, kPlain, 100)));
        b.start();
        seed_levels(b.ctx());
        b.pet(1).shield_bank_.add(0, 1000, 48, 0);
        slot_round(b);
        CHECK_EQ(b.pet(1).hp(), kHp, "全盾承伤无体力损失");
        CHECK_EQ(b.ctx().ability_levels[1][0], 0, "无体力损失不等于已击败，照常消强");
    }
    {
        ScenarioBattle b(make_party(pet(4947, kGaia, 300)), make_party(pet(2, kPlain, 100)));
        b.start();
        seed_levels(b.ctx());
        b.ctx().grant_immunity(1, ImmunityType::STAT_CLEAR, coverage_all());
        slot_round(b);
        CHECK_EQ(b.ctx().ability_levels[1][0], 2, "免消强保护照常由原语裁定");
    }
    {
        auto missed = pet(4947, kGaia, 300);
        missed.skills[0].must_hit = false;
        missed.skills[0].accuracy = 0;
        ScenarioBattle b(make_party(missed), make_party(pet(2, kPlain, 100)));
        b.start();
        seed_levels(b.ctx());
        slot_round(b);
        CHECK_EQ(b.pet(1).hp(), kHp, "Miss 对照没有红伤");
        CHECK_EQ(b.ctx().ability_levels[1][0], 2, "Miss 不武装消强");
    }
    {
        ScenarioBattle b(make_party(pet(4947, kGaia, 300, 2000)), make_party(pet(2, kPlain, 100)));
        auto& ctx = b.ctx();
        ctx.enable_tape(true);
        b.start();
        seed_levels(ctx);
        b.pet(1).hp() = 1;
        slot_round(b);
        CHECK(ctx.is_death_registered(1, 0), "对手被同一刀正式击败");
        CHECK_EQ(count_removals(ctx), 0, "击败时不发消强，不能被死亡的自动清等级混淆");
        b.submit_operation(1, Action::CHOOSE_PET, 1);
        CHECK_EQ(count_removals(ctx), 0, "旧桥不落到替补");
    }
}

void check_clone() {
    LocalBattleControl b;
    const auto root = b.start({SeerRobot(make_party(pet(3440, kPure, 300))),
                               SeerRobot(make_party(pet(2, kPlain, 100)))}, 9114u, 0, true);
    CHECK(root, root.error);
    const auto turn = [&](LocalBattleControl::Id id, bool strike) {
        auto result = b.submit(id, 0, strike ? BattleCloneAction::SelectSkill : BattleCloneAction::Skip, 0);
        CHECK(result.primary.ok, result.primary.error);
        result = b.submit(id, 1, strike ? BattleCloneAction::Skip : BattleCloneAction::SelectSkill, 1);
        CHECK(result.primary.ok, result.primary.error);
    };
    const auto state = [&](LocalBattleControl::Id id) {
        const auto* ctx = b.context(id);
        REQUIRE(ctx != nullptr);
        CHECK(ctx->need_input() && ctx->currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT,
              "两局均返回真实输入点");
        const auto& foe = ctx->seerRobot[1].elfPets[ctx->on_stage[1]];
        return std::tuple{ctx->ability_levels[1][0], foe.hp(), foe.skills[1].pp,
                          ctx->roundCount, ctx->rng().state()};
    };
    turn(root.id, false);
    CHECK_EQ(std::get<0>(state(root.id)), 2, "真剑舞为对手建立 +2");
    const auto branch = b.clone(root.id);
    CHECK(branch, branch.error);
    CHECK(state(branch.id) == state(root.id), "克隆保留享受消强前的等级和 RNG");
    for (const bool attack : {true, false, true}) {
        const auto before = state(root.id);
        turn(branch.id, attack);
        CHECK(state(root.id) == before, "只推进克隆时母局不变");
        CHECK_EQ(std::get<0>(state(branch.id)), attack ? 0 : 2, "克隆中的 1147 真正清掉等级且不残留");
        turn(root.id, attack);
        CHECK(state(root.id) == state(branch.id), "母局和克隆逐轮推进一致");
    }
}

}  // namespace

int main() {
    REQUIRE(PetFactory::initialize_runtime_data());
    check_slices();
    check_live_target(false);
    check_live_target(true);
    check_other_outcomes();
    check_clone();
}
