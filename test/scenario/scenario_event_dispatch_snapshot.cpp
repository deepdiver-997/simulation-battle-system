#include <utils/sbs_rand.h>
// 场景：事件中心投递语义 —— 波次序、派发期 id 快照、回调自删安全、缓冲复用不残留。
//
// 背景：emit 只入队，FSM 在每个时点的桶跑完后统一 drain 投递；投递时 watcher 可能增删，
// 所以 deliver 按 **id 快照** 迭代；回调可能删自己，所以调用前 **拷贝一份 fn**（2026-09-14
// 踩过：effect 2006 的闭包在自删后读到已释放内存）。投递侧的波次缓冲与 id 快照缓冲都按
// 线程复用（稳态零分配）——复用不能改变任何投递语义，本场景就是这道防线。
//
// 验证点：
//   P1 波次序：A 监听 EVENT_HIT 并在回调里 emit EVENT_TAKE_DAMAGE，B 监听后者 →
//      一次 drain 内 A 先 B 后（B 属第二波），且各恰好一次。
//   P2 回调自删安全：C 在回调里 remove_watcher(自己) 之后继续读自己的捕获（字符串 +
//      向量）——值必须完好；C 只触发一次，第二次 drain 不再触发。
//   P3 派发期快照：D、E 同监听 EVENT_DEATH，D 在回调里删掉 E → 本次投递 E 不得触发
//      （按活表迭代会失效或误触发）。
//   P4 缓冲复用不残留：连续两轮各 emit 40 个事件，计数恰为 40 / 40（波次缓冲若不清，
//      上一轮事件会被再次投递）。
// 变异对照：deliver 改成直接迭代活表（不快照）→ P3 转红；drain 去掉波次缓冲清理 →
// P4 计数翻倍转红。
// 口径依据：include/effects/event_center.h 的 drain / deliver 注释（投递策略、重入与循环、
// 回调自删必须先拷贝 fn）。
#include <entities/pet_factory.h>

#include <array>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "scenario_harness.h"

namespace {

constexpr int kPlainSkill = 10001;   // 撞击

ElfPet plain_pet(int id, const char* name, int speed) {
    return scenario::make_pet(id, name, {kPlainSkill, kPlainSkill, kPlainSkill, kPlainSkill,
                                         kPlainSkill},
                              speed, /*atk=*/20, /*hp=*/20000);
}

int register_team_watcher(BattleContext& ctx, EventType type,
                          std::function<void(BattleContext*, const BattleEvent&)> fn) {
    // TEAM 作用域：绕开 ON_STAGE 的 valid_id 过滤（本场景只关心投递语义）。
    return ctx.event_center_.register_watcher(type, /*owner=*/0, /*register_round=*/0,
                                              /*duration_rounds=*/0, /*once=*/false, std::move(fn),
                                              WatcherScope::TEAM);
}

BattleEvent make_event(EventType type, int actor = 0, int target = 1) {
    BattleEvent event{type, actor, target, /*amount=*/0};
    return event;
}

}  // namespace

int main() {
    if (!PetFactory::initialize_runtime_data()) {
        std::cerr << "failed to init runtime data" << std::endl;
        return 1;
    }

    scenario::ScenarioBattle battle(scenario::make_party(plain_pet(0, "甲方", 100)),
                                    scenario::make_party(plain_pet(1, "乙方", 90)));
    battle.start();
    BattleContext& ctx = battle.ctx();

    // ================= P1：波次序 =================
    {
        std::vector<std::string> order;
        register_team_watcher(ctx, EventType::EVENT_HIT,
                              [&order, &ctx](BattleContext*, const BattleEvent&) {
                                  order.push_back("A");
                                  ctx.event_center_.emit(make_event(EventType::EVENT_TAKE_DAMAGE));
                              });
        register_team_watcher(ctx, EventType::EVENT_TAKE_DAMAGE,
                              [&order](BattleContext*, const BattleEvent&) { order.push_back("B"); });
        ctx.event_center_.emit(make_event(EventType::EVENT_HIT));
        ctx.event_center_.drain(&ctx, ctx.roundCount);
        REQUIRE(order.size() == 2);
        CHECK(order[0] == "A", "第一波先投递触发方");
        CHECK(order[1] == "B", "回调内 emit 的事件在下一波投递");
        order.clear();
        ctx.event_center_.drain(&ctx, ctx.roundCount);   // 空队列：不得重复投递
        CHECK(order.empty(), "没有新事件时 drain 不投递任何东西");
        std::cout << "  [P1] 波次序 OK" << std::endl;
    }

    // ================= P2：回调自删后仍可读自己的捕获 =================
    {
        auto fires = std::make_shared<int>(0);
        auto self_id = std::make_shared<int>(0);
        // 捕获按值持有的数据：自删会析构 watchers_ 里的条目，若投递前没拷贝 fn，
        // 这两个对象已经没了，下面的读取就是读已释放内存。
        const std::string captured_name = "closure-payload-0123456789";
        const std::vector<int> captured_ids{7, 8, 9, 10, 11};
        auto seen_name = std::make_shared<std::string>();
        auto seen_ids = std::make_shared<std::vector<int>>();
        *self_id = register_team_watcher(
            ctx, EventType::EVENT_SKILL_INVALID,
            [fires, self_id, captured_name, captured_ids, seen_name, seen_ids,
             &ctx](BattleContext*, const BattleEvent&) {
                ++*fires;
                ctx.event_center_.remove_watcher(*self_id);   // 回调内自删
                *seen_name = captured_name;                   // 自删之后继续读捕获
                *seen_ids = captured_ids;
            });
        ctx.event_center_.emit(make_event(EventType::EVENT_SKILL_INVALID));
        ctx.event_center_.drain(&ctx, ctx.roundCount);
        CHECK_EQ(*fires, 1, "自删的 watcher 本次照常触发一次");
        CHECK(*seen_name == captured_name, "自删后闭包捕获仍完好（投递前拷贝了 fn）");
        CHECK(*seen_ids == captured_ids, "自删后捕获的向量内容完好");
        ctx.event_center_.emit(make_event(EventType::EVENT_SKILL_INVALID));
        ctx.event_center_.drain(&ctx, ctx.roundCount);
        CHECK_EQ(*fires, 1, "自删之后不再触发");
        std::cout << "  [P2] 回调自删安全 OK" << std::endl;
    }

    // ================= P3：派发期 id 快照 =================
    {
        auto d_fires = std::make_shared<int>(0);
        auto e_fires = std::make_shared<int>(0);
        auto e_id = std::make_shared<int>(0);
        register_team_watcher(ctx, EventType::EVENT_DEATH,
                              [d_fires, e_id, &ctx](BattleContext*, const BattleEvent&) {
                                  ++*d_fires;
                                  ctx.event_center_.remove_watcher(*e_id);   // 删同类型的后来者
                              });
        *e_id = register_team_watcher(ctx, EventType::EVENT_DEATH,
                                      [e_fires](BattleContext*, const BattleEvent&) { ++*e_fires; });
        ctx.event_center_.emit(make_event(EventType::EVENT_DEATH));
        ctx.event_center_.drain(&ctx, ctx.roundCount);
        CHECK_EQ(*d_fires, 1, "删除方照常触发");
        CHECK_EQ(*e_fires, 0, "被删的 watcher 在本次投递中不得触发（按 id 快照迭代）");
        ctx.event_center_.emit(make_event(EventType::EVENT_DEATH));
        ctx.event_center_.drain(&ctx, ctx.roundCount);
        CHECK_EQ(*e_fires, 0, "已删除的 watcher 之后也不再触发");

        // P3b：派发期间**注册**同类型的新 watcher —— 快照语义下它不得收到当前这个事件
        // （按活表迭代会把新 id 也算进本次循环，等于事件被投递给"事件发生之后才登记"的
        // 监听者，时序口径就变了）。
        auto late_fires = std::make_shared<int>(0);
        auto host_fires = std::make_shared<int>(0);
        register_team_watcher(ctx, EventType::EVENT_VANISH,
                              [host_fires, late_fires, &ctx](BattleContext*, const BattleEvent&) {
                                  ++*host_fires;
                                  register_team_watcher(
                                      ctx, EventType::EVENT_VANISH,
                                      [late_fires](BattleContext*, const BattleEvent&) {
                                          ++*late_fires;
                                      });
                              });
        ctx.event_center_.emit(make_event(EventType::EVENT_VANISH));
        ctx.event_center_.drain(&ctx, ctx.roundCount);
        CHECK_EQ(*host_fires, 1, "派发期间注册的宿主 watcher 照常触发一次");
        CHECK_EQ(*late_fires, 0, "派发期间新注册的 watcher 不得收到当前事件（按 id 快照迭代）");
        ctx.event_center_.emit(make_event(EventType::EVENT_VANISH));
        ctx.event_center_.drain(&ctx, ctx.roundCount);
        CHECK_EQ(*host_fires, 2, "下一个事件：宿主 watcher 再次触发");
        CHECK_EQ(*late_fires, 1, "下一个事件起，新注册的 watcher 恰好收到一次");
        std::cout << "  [P3] 派发期快照 OK" << std::endl;
    }

    // ================= P4：缓冲复用不残留 =================
    {
        auto hits = std::make_shared<int>(0);
        register_team_watcher(ctx, EventType::EVENT_ANOMALY_APPLIED,
                              [hits](BattleContext*, const BattleEvent&) { ++*hits; });
        for (int round = 0; round < 2; ++round) {
            const int before = *hits;
            for (int i = 0; i < 40; ++i) {
                ctx.event_center_.emit(make_event(EventType::EVENT_ANOMALY_APPLIED));
            }
            ctx.event_center_.drain(&ctx, ctx.roundCount);
            CHECK_EQ(*hits - before, 40, "一轮 40 个事件恰好投递 40 次（波次缓冲不残留）");
            ctx.event_center_.drain(&ctx, ctx.roundCount);
            CHECK_EQ(*hits - before, 40, "重复 drain 不得重复投递");
        }
        std::cout << "  [P4] 缓冲复用不残留 OK" << std::endl;
    }

    std::cout << "scenario_event_dispatch_snapshot PASS" << std::endl;
    return 0;
}
