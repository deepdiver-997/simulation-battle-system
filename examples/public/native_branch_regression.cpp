// API regressions for the in-process controller, with synthetic effects only.
#include "bare_pet.h"
#include "public_harness.h"

#include <fsm/local_battle_control.h>
#include <primitives/battle_primitives.h>

#include <iostream>

namespace {
using examples::check_eq;
using examples::check_true;
using Action = BattleCloneAction;
using Id = LocalBattleControl::Id;
using Stop = BattleChanceStop;

constexpr int kTestSkill = 91201;
constexpr int kBrokenSkill = 91202;

int damage_pick(BattleContext& ctx, int effect, int actor, int target) {
    const ChanceOption choices[] = {{17, 1}, {33, 3}};
    auto point = chance_site(ChanceSiteKind::NativeSkill, effect, 0, actor, target);
    return ctx.choose_weighted(choices, point);
}

EffectResult coin(BattleContext* ctx, const EffectArgs& args) {
    const int actor = args.int_args[0], target = args.int_args[1];
    deal_true_damage(ctx, target, damage_pick(*ctx, kTestSkill, actor, target), actor);
    return EffectResult::kOk;
}

EffectResult broken_coin(BattleContext* ctx, const EffectArgs& args) {
    const int actor = args.int_args[0], target = args.int_args[1];
    const int damage = damage_pick(*ctx, kBrokenSkill, actor, target);
    // Deliberately violate the runtime RNG contract on the second outcome only.
    if (damage == 33) ctx->seed_rng(19);
    deal_true_damage(ctx, target, damage, actor);
    return EffectResult::kOk;
}

BattleChanceOptions choices_for(int effect, std::size_t budget = 8) {
    return {budget, [effect](const ChancePoint& p) {
        return p.kind == ChanceSiteKind::NativeSkill && p.rule_id == effect;
    }};
}

Id start(LocalBattleControl& ctl, int hp = 500, int effect = kTestSkill) {
    auto coin_move = examples::skill_bare(91211, "Synthetic decision", 0, 100, 5, true);
    coin_move.type = SkillType::Attribute;
    auto effect_node = EffectFactory::getInstance().getEffect(effect, EffectArgs(std::vector<int>{0, 0}));
    coin_move.add_effect_node(SkillExecResult::HIT, {std::move(effect_node), State::BATTLE_FIRST_SKILL_EFFECT});
    const auto quiet = examples::skill_bare(91212, "Quiet", 0, 100, 5, true);
    const auto caster = examples::pet_bare(11, "Caster", {coin_move, quiet, quiet, quiet, quiet}, 100, 500, 120);
    const auto target = examples::pet_bare(12, "Target", {quiet, quiet, quiet, quiet, quiet}, 100, hp, 100);
    // No earlier draws. With seed 4 the first natural weighted ticket picks 17.
    const auto opened = ctl.start({SeerRobot(examples::party_of(caster)), SeerRobot(examples::party_of(target))}, 4);
    check_true(static_cast<bool>(opened), opened.error);
    return opened.id;
}

LocalBattleControl::View view(const LocalBattleControl& ctl, Id id) {
    auto result = ctl.inspect(id);
    check_true(result.has_value(), "expected an inspectable ID");
    return std::move(*result);
}

void select_skill(LocalBattleControl& ctl, Id id) {
    const auto selected = ctl.run(id, {0, Action::SelectSkill, 0});
    check_true(selected.report.stop == Stop::Complete && selected.branches.size() == 1 &&
                   selected.branches.front().id == id && view(ctl, id).next_player == 1,
               "first input retains its ID and waits for the other seat");
}

LocalBattleControl::RunResult split_round(LocalBattleControl& ctl, Id id) {
    select_skill(ctl, id);
    auto result = ctl.run(id, {1, Action::Skip});
    check_true(result.report.stop == Stop::Complete && result.branches.size() == 2 && !ctl.inspect(id),
               "whole split retires the parent ID");
    check_true(result.branches[0].weight == 0.25L && result.branches[1].weight == 0.75L &&
                   result.branches[0].dispatch_id == 1 && result.branches[1].dispatch_id == 2,
               "leaf weights and dispatch IDs are local to this run");
    return result;
}

void continue_one_of_two_siblings() {
    LocalBattleControl ctl;
    const auto parent = start(ctl);
    check_true(ctl.set_auto_branching(parent, choices_for(kTestSkill)).ok, "enable automatic branching");
    const auto first = split_round(ctl, parent);
    const auto left = first.branches[0].id, right = first.branches[1].id;
    const auto sibling = view(ctl, right);
    check_eq(view(ctl, left).active_hp[1], 483, "first low-damage leaf");
    check_eq(sibling.active_hp[1], 467, "first high-damage leaf");

    const auto second = split_round(ctl, left);
    const auto low = second.branches[0].id, high = second.branches[1].id;
    check_true(low > right && high > low, "controller IDs are not reused across dispatch batches");
    check_eq(view(ctl, low).round, sibling.round + 1, "continue just the selected branch for another round");
    check_eq(view(ctl, low).active_hp[1], 466, "low-damage grandchild carries parent HP");
    check_eq(view(ctl, high).active_hp[1], 450, "high-damage grandchild carries parent HP");
    check_true(view(ctl, right).state_json == sibling.state_json, "another round did not advance the untouched sibling");
    check_true(ctl.close(low) && !ctl.inspect(low) && ctl.inspect(high) && ctl.inspect(right),
               "closing one grandchild leaves other IDs usable");
}

void terminal_and_live_leaves() {
    LocalBattleControl ctl;
    const auto parent = start(ctl, 25);
    check_true(ctl.set_auto_branching(parent, choices_for(kTestSkill)).ok, "enable terminal split");
    const auto result = split_round(ctl, parent);
    const auto& live = result.branches[0];
    const auto& dead = result.branches[1];
    const auto finished = view(ctl, dead.id);
    check_true(!live.terminal && view(ctl, live.id).next_player == 0 && view(ctl, live.id).active_hp[1] == 8,
               "surviving leaf waits for the next input");
    check_true(dead.terminal && finished.terminal && finished.state == State::FINISHED &&
                   finished.next_player == -1 && finished.active_hp[1] == 0, "same batch also delivers a terminal leaf");
    const auto rejected = ctl.run(dead.id, {0, Action::Skip});
    check_true(rejected.report.stop == Stop::Failed && rejected.branches.empty() &&
                   view(ctl, dead.id).state_json == finished.state_json, "terminal IDs reject input without being retired");
    check_true(!ctl.clone(live.id) && !ctl.mirror(live.id), "managed IDs cannot be manually cloned or mirrored");
    check_true(ctl.set_auto_branching(live.id, std::nullopt).ok && !ctl.context(live.id) &&
                   !ctl.clone(live.id) && !ctl.mirror(live.id), "disabling enumeration does not release the managed context");
    const auto next = ctl.run(live.id, {0, Action::Skip});
    check_true(next.report.stop == Stop::Complete && next.branches.size() == 1 &&
                   next.branches.front().id == live.id && view(ctl, live.id).next_player == 1,
               "live sibling can still be driven without automatic enumeration");
    check_true(ctl.close(dead.id) && ctl.inspect(live.id), "closing the terminal leaves the living battle alone");
}

void failed_batch_preserves_completed_leaf_and_root() {
    LocalBattleControl ctl;
    const auto root = start(ctl, 500, kBrokenSkill);
    check_true(ctl.set_auto_branching(root, choices_for(kBrokenSkill)).ok, "arm the failure fixture");
    select_skill(ctl, root);
    const auto waiting = view(ctl, root);
    check_true(ctl.set_auto_branching(root, choices_for(kBrokenSkill, 0)).ok, "set an empty budget");
    const auto idle = ctl.run(root, {1, Action::Skip});
    check_true(idle.report.stop == Stop::BudgetExhausted && idle.report.advances == 0 && idle.branches.empty() &&
                   idle.report.pending_mass == 1 && view(ctl, root).state_json == waiting.state_json,
               "zero budget schedules the root without executing it");

    check_true(ctl.set_auto_branching(root, choices_for(kBrokenSkill)).ok, "restore the working budget");
    const auto failed = ctl.run(root, {1, Action::Skip});
    check_true(failed.report.stop == Stop::Failed && failed.report.advances == 2 && failed.branches.size() == 1 &&
                   failed.report.completed_mass == 0.25L && failed.report.failed_mass == 0.75L &&
                   failed.report.pending_mass == 0 && failed.report.diagnostic.find("RNG changed") != std::string::npos,
               "a replay failure accounts for its mass without hiding the completed leaf");
    check_true(view(ctl, root).state_json == waiting.state_json, "failure leaves the original action wait unchanged");
    const auto& child = failed.branches.front();
    const auto retained = view(ctl, child.id);
    check_true(child.id != root && child.trace.size() == 1 && child.trace.front().enumerated &&
                   retained.active_hp[1] == 483, "completed child remains valid after the failed sibling");
    check_true(ctl.set_auto_branching(root, BattleChanceOptions{8, [](const ChancePoint&) { return false; }}).ok,
               "enable a natural replay of the preserved root");
    const auto retry = ctl.run(root, {1, Action::Skip});
    check_true(retry.report.stop == Stop::Complete && retry.branches.size() == 1 &&
                   retry.branches.front().id == root && retry.branches.front().weight == 1 &&
                   retry.branches.front().trace.size() == 1 && !retry.branches.front().trace.front().enumerated &&
                   view(ctl, root).active_hp[1] == 483, "same input can finish naturally on the original ID");
    check_true(view(ctl, child.id).state_json == retained.state_json, "retry did not touch the prior published child");
}
}

int main() {
    auto& effects = EffectFactory::getInstance();
    effects.registerAuditedSkillEffect(kTestSkill, &coin, __FILE__);
    effects.registerAuditedSkillEffect(kBrokenSkill, &broken_coin, __FILE__);
    continue_one_of_two_siblings();
    terminal_and_live_leaves();
    failed_batch_preserves_completed_leaf_and_root();
    std::cout << "native branch regression PASS\n";
}
