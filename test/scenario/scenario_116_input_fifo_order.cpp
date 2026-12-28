// 场景 116 —— 输入缓冲区 FIFO 与提交顺序（2026-12-21，用户定稿）
//
// 口径（用户 2026-12-21）：
//   ① ctx 的输入缓冲区是一个 FIFO：FSM 在等输入的时点每次取**队首一包**解析，
//      解析顺序 = 写入顺序，不看座位号、不看"轮到谁"；
//   ② "先提交"以**提交成功**为准：0 号先交了一组非法输入、1 号交了合法的、0 号才重交
//      成功 → 算 1 号先提交，第二回合起 1 号先登场；
//   ③ 多出来的包不报错，留在缓冲区下次接着用；只有坏包报错（残包 / 非法动作 /
//      该方本窗口已交过）；
//   ④ "本窗口首个提交成功方"落在 ctx->first_submitted_side，只记事实、不裁决登场
//      先后——首回合双方中切仍强制房主先登场（场景 111 的规则原样保留）。
//
// 本场景直接往缓冲区连排若干包再驱动 FSM（单线程 harness，覆盖内核的解析顺序）。
// 服务端 Room 是否按到达顺序写缓冲区由 test_server_e2e.cpp 的 Room 用例覆盖。
//
// 变异对照（摘掉实现本场景必须转红）：
//   · 去掉 handle_OperationChooseSkillMedicament 的"该方已交过"守卫 → D；
//   · 不写 first_submitted_side / 首回合判定不读它        → B、E；
//   · pop_input 不按队首取（改回整包 clear）              → A、C。

#include <entities/pet_factory.h>

#include "scenario_harness.h"

#include <atomic>
#include <thread>
#include <utility>

using namespace scenario;

namespace {

constexpr int kHit = 10162;
using Action = BattleFsm::ActionType;

std::array<int, 5> same5(int id = kHit) { return {id, id, id, id, id}; }

ElfPet plain(int speed = 100) {
    return make_pet(1, "宠", same5(), speed, /*atk=*/1, 9000);
}

// 一支带阵亡替补的队伍：切 5 号位是**引擎级**非法动作（能过服务端的下标范围校验，
// 只有 FSM 的合法性判定拦得住）——对应"0 号先提交了一组到缓冲区但是不合法"。
std::array<ElfPet, 6> party_with_dead_reserve() {
    auto party = make_party(plain());
    party[5].hp() = 0;
    return party;
}

// 记错误回执的控制块（StubControlBlock 把 async_write 全丢了）：谁收到了什么错。
struct RecordingControlBlock : IControlBlock {
    std::vector<std::pair<int, std::string>> errors;
    void wait_for_input(BattleContext*) override {}
    void async_write(int player, const std::string& data, BattleContext*, BattleFsm*) override {
        errors.emplace_back(player, data);
    }
    void on_fsm_paused(BattleContext*) override {}
};

// ENTER 顺序探针（与场景 111 同款 watcher）。
static std::vector<int> g_enter_seq;

void register_enter_watchers(BattleContext& ctx) {
    g_enter_seq.clear();
    for (int side = 0; side <= 1; ++side) {
        ctx.event_center_.register_watcher(
            EventType::EVENT_ENTER_STAGE, side, ctx.roundCount, /*duration_rounds=*/0,
            /*once=*/false,
            [side](BattleContext*, const BattleEvent& ev) {
                if (ev.actor == side) {
                    g_enter_seq.push_back(side);
                }
            },
            WatcherScope::TEAM);
    }
}

struct Fixture {
    // 先于对局构造、晚于对局析构：ctx 只持裸指针。
    RecordingControlBlock recorder;
    std::unique_ptr<ScenarioBattle> battle;

    explicit Fixture(const std::array<ElfPet, 6>& party0 = make_party(plain()),
                     const std::array<ElfPet, 6>& party1 = make_party(plain()))
        : battle(std::make_unique<ScenarioBattle>(party0, party1)) {
        battle->ctx().control_block_ = &recorder;
    }
};

// 往 ctx 输入缓冲区**排**一个包，不驱动 FSM。
void queue(Fixture& f, int player, Action action, int index) {
    const int packet[4] = {player, static_cast<int>(action), index, 0};
    f.battle->ctx().push_input(packet);
}

void play_round(Fixture& f) {
    f.battle->submit_operation(0, Action::SELECT_SKILL, 0);
    f.battle->submit_operation(1, Action::SELECT_SKILL, 0);
    f.battle->drive();
}

int first_side(const Fixture& f) { return static_cast<int>(f.battle->ctx().first_submitted_side); }

// 恰好一条错误，且发给了指定的一方、文案含 needle。
bool only_error(const Fixture& f, int player, const char* needle) {
    return f.recorder.errors.size() == 1 && f.recorder.errors[0].first == player &&
           f.recorder.errors[0].second.find(needle) != std::string::npos;
}

}  // namespace

int main() {
    if (!PetFactory::initialize_runtime_data()) {
        std::cerr << "failed to init runtime data" << std::endl;
        return 1;
    }

    // ════════════════════════════════════════════════════════════════
    // A 用户的例子：0 先交非法 → 1 交合法 → 0 才重交成功 ⇒ 1 号先提交、先登场
    //    三个包在 FSM 解析之前就已全在缓冲区里，一次推进连解析。
    // ════════════════════════════════════════════════════════════════
    {
        Fixture f(party_with_dead_reserve());
        register_enter_watchers(f.battle->ctx());
        f.battle->start();
        play_round(f);  // R1 普攻回合：把"首回合强制房主先"过掉
        g_enter_seq.clear();

        queue(f, 0, Action::CHOOSE_PET, 5);  // 非法：切阵亡位
        queue(f, 1, Action::CHOOSE_PET, 1);  // 合法
        queue(f, 0, Action::CHOOSE_PET, 1);  // 0 号重交，合法
        f.battle->drive();

        CHECK_EQ(g_enter_seq.size(), 2u, "A) 前置：本回合两次登场");
        CHECK(g_enter_seq[0] == 1 && g_enter_seq[1] == 0,
              "A1) ★ 提交成功才算先：1 号先交成 → 第二回合起 1 号先登场（0 号最早交的是坏包）");
        CHECK(only_error(f, 0, "rejected"), "A2) 只有 0 号收到一条拒绝，且发给了提交方");
        CHECK_EQ(f.battle->ctx().roundCount, 2, "A3) 本回合打完、停在下一个选择窗口");
        std::cout << "  [A] 0 非法 → 1 合法 → 0 合法 ⇒ 1 号先 通过\n";
    }

    // ════════════════════════════════════════════════════════════════
    // B 标记逐包可见：坏包不算提交；1 号受理那一刻 1 号已登场、0 号原地不动
    // ════════════════════════════════════════════════════════════════
    {
        Fixture f(party_with_dead_reserve());
        f.battle->start();
        play_round(f);
        auto& ctx = f.battle->ctx();
        CHECK_EQ(first_side(f), -1, "B0) 新窗口：还没有人交成");

        queue(f, 0, Action::CHOOSE_PET, 5);
        f.battle->drive();
        CHECK(only_error(f, 0, "rejected"), "B1) 0 号的非法包被拒");
        CHECK_EQ(first_side(f), -1, "B2) ★ 交了非法包不算提交：标记仍是 -1");
        CHECK(ctx.on_stage[0] == 0 && ctx.on_stage[1] == 0, "B3) 没有任何一方登场");

        queue(f, 1, Action::CHOOSE_PET, 1);
        f.battle->drive();
        CHECK_EQ(first_side(f), 1, "B4) ★ 1 号先交成 → 标记 = 1");
        CHECK(!ctx.operation_collected[0] && ctx.operation_collected[1], "B5) 只收到了 1 号的");
        CHECK(ctx.on_stage[1] == 1 && ctx.on_stage[0] == 0,
              "B6) ★ 1 号已经登场（第二回合起受理即切），0 号还在场上原地");

        queue(f, 0, Action::CHOOSE_PET, 1);
        f.battle->drive();
        CHECK(ctx.on_stage[0] == 1, "B7) 0 号随后登场");
        CHECK_EQ(ctx.roundCount, 2, "B8) 双方交齐，本回合打完");
        CHECK_EQ(first_side(f), -1, "B9) 进入新窗口：标记随收集窗口复位");
        std::cout << "  [B] 首个提交成功方标记 通过\n";
    }

    // ════════════════════════════════════════════════════════════════
    // C 多出来的包不报错、留给下次：一次推进连打两个回合
    // ════════════════════════════════════════════════════════════════
    {
        Fixture f;
        register_enter_watchers(f.battle->ctx());
        f.battle->start();
        queue(f, 0, Action::SELECT_SKILL, 0);  // R1 双方
        queue(f, 1, Action::SELECT_SKILL, 0);
        queue(f, 1, Action::CHOOSE_PET, 1);    // R2 的包提前到了，而且 1 号在前
        queue(f, 0, Action::CHOOSE_PET, 1);
        f.battle->drive();

        CHECK(f.recorder.errors.empty(), "C1) ★ 提前交的两个包没有报错");
        CHECK_EQ(f.battle->ctx().roundCount, 2, "C2) 一次推进连打完两个回合（R2 的包没被丢）");
        CHECK(g_enter_seq.size() == 2 && g_enter_seq[0] == 1 && g_enter_seq[1] == 0,
              "C3) ★ R2 按写入顺序：1 号先登场");
        CHECK(f.battle->ctx().is_empty, "C4) 缓冲区已清空，FSM 回到等输入");

        play_round(f);
        CHECK_EQ(f.battle->ctx().roundCount, 3, "C5) 之后按老办法提交照常推进");
        CHECK(f.recorder.errors.empty(), "C6) 全程无错误回执");
        std::cout << "  [C] 多余的包留给下次 通过\n";
    }

    // ════════════════════════════════════════════════════════════════
    // D 同一方连交两次：第二包被拒并消费，第一包的动作不变，也不漂到下一个窗口
    // ════════════════════════════════════════════════════════════════
    {
        Fixture f;
        register_enter_watchers(f.battle->ctx());
        f.battle->start();
        play_round(f);  // R1
        g_enter_seq.clear();
        auto& ctx = f.battle->ctx();

        queue(f, 0, Action::CHOOSE_PET, 1);  // 第一次：切 1 号位
        queue(f, 0, Action::CHOOSE_PET, 2);  // 第二次：想改成 2 号位
        queue(f, 1, Action::CHOOSE_PET, 1);
        f.battle->drive();

        CHECK(only_error(f, 0, "already submitted"),
              "D1) ★ 0 号的第二包被拒：action already submitted（发还提交方）");
        CHECK(ctx.on_stage[0] == 1 && ctx.on_stage[1] == 1,
              "D2) ★ 第一次交的切换生效（1 号位），没有被第二包改成 2 号位");
        CHECK(g_enter_seq.size() == 2 && g_enter_seq[0] == 0 && g_enter_seq[1] == 1,
              "D3) 登场顺序 = 写入顺序 0 → 1");
        CHECK_EQ(ctx.roundCount, 2, "D4) 本回合打完");
        CHECK(ctx.is_empty, "D5) 被拒的包已消费，没有留在缓冲区");

        f.recorder.errors.clear();
        play_round(f);
        CHECK_EQ(ctx.roundCount, 3, "D6) 下一个窗口正常打完");
        CHECK(f.recorder.errors.empty(), "D7) ★ 下一个窗口干净：被拒的包没有漂过来");
        std::cout << "  [D] 同一方连交两次 通过\n";
    }

    // ════════════════════════════════════════════════════════════════
    // E 首回合：标记记事实，登场仍强制房主先（场景 111 规则不变）
    // ════════════════════════════════════════════════════════════════
    {
        Fixture f;
        register_enter_watchers(f.battle->ctx());
        f.battle->start();
        auto& ctx = f.battle->ctx();

        queue(f, 1, Action::CHOOSE_PET, 1);
        f.battle->drive();
        CHECK_EQ(first_side(f), 1, "E1) ★ 标记记的是事实：挑战方先交成 → 1");
        CHECK(ctx.on_stage[1] == 0, "E2) 首回合挑战方的切换被缓冲");

        queue(f, 0, Action::CHOOSE_PET, 1);
        f.battle->drive();
        CHECK(g_enter_seq.size() == 2 && g_enter_seq[0] == 0 && g_enter_seq[1] == 1,
              "E3) ★ 首回合仍强制房主先登场（标记不参与裁决）");
        CHECK_EQ(ctx.roundCount, 1, "E4) 首回合打完");
    }
    {
        // 对照：房主先交成 → 标记 0
        Fixture f;
        register_enter_watchers(f.battle->ctx());
        f.battle->start();
        auto& ctx = f.battle->ctx();
        queue(f, 0, Action::CHOOSE_PET, 1);
        f.battle->drive();
        CHECK_EQ(first_side(f), 0, "E5) 房主先交成 → 标记 = 0");
        CHECK(ctx.on_stage[0] == 1 && ctx.on_stage[1] == 0, "E6) 房主的切换立即生效");
        queue(f, 1, Action::CHOOSE_PET, 1);
        f.battle->drive();
        CHECK(g_enter_seq.size() == 2 && g_enter_seq[0] == 0 && g_enter_seq[1] == 1,
              "E7) 登场序 0 → 1");
        std::cout << "  [E] 首回合房主优先·标记记事实 通过\n";
    }

    // ════════════════════════════════════════════════════════════════
    // F 残包：不足一个整包按坏包丢弃并报错，FSM 回到等输入
    // ════════════════════════════════════════════════════════════════
    {
        Fixture f;
        f.battle->start();
        auto& ctx = f.battle->ctx();
        const char junk[5] = {1, 0, 0, 0, 0};
        ctx.m_buffer.assign(junk, junk + sizeof(junk));  // 单线程 harness 直接写：模拟半截数据
        ctx.is_empty = false;
        f.battle->drive();

        CHECK(only_error(f, 0, "invalid input length"), "F1) 残包报错");
        CHECK(ctx.is_empty && ctx.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT,
              "F2) 残包已丢弃，回到选择窗口等输入");
        play_round(f);
        CHECK_EQ(ctx.roundCount, 1, "F3) 之后的整包照常受理");
        CHECK_EQ(f.recorder.errors.size(), 1u, "F4) 没有重复报同一个残包");
        std::cout << "  [F] 残包丢弃 通过\n";
    }

    // ════════════════════════════════════════════════════════════════
    // G 缓冲区自己的锁：多线程并发写、单线程读——包不丢，同一生产者的包不乱序
    //    （Room 的 IO 线程写 / battle_pool 线程读就是这对关系。）
    // ════════════════════════════════════════════════════════════════
    {
        Fixture f;
        auto& ctx = f.battle->ctx();
        constexpr int kProducers = 4;
        constexpr int kPerProducer = 2000;
        std::atomic<int> producers_done{0};
        // 不释放推进锁：缓冲区仍须允许独立收发。
        std::lock_guard run_lock(ctx.run_mutex);
        std::vector<std::thread> producers;
        for (int p = 0; p < kProducers; ++p) {
            producers.emplace_back([&, p] {
                for (int i = 0; i < kPerProducer; ++i) {
                    const int packet[4] = {p, i, 0, 0};
                    ctx.push_input(packet);
                }
                ++producers_done;
            });
        }
        std::vector<int> seen(kProducers, 0);
        int popped = 0;
        while (popped < kProducers * kPerProducer) {
            int out[4] = {0, 0, 0, 0};
            if (!ctx.pop_input(out)) {
                if (producers_done.load() == kProducers && !ctx.input_pending()) break;
                std::this_thread::yield();
                continue;
            }
            CHECK(out[0] >= 0 && out[0] < kProducers, "G0) 包头未损坏");
            CHECK_EQ(out[1], seen[static_cast<std::size_t>(out[0])],
                     "G1) ★ 同一生产者的包保持先后（input_mutex 保护的 FIFO）");
            ++seen[static_cast<std::size_t>(out[0])];
            ++popped;
        }
        for (std::thread& t : producers) t.join();
        CHECK_EQ(popped, kProducers * kPerProducer, "G) 并发收发没有丢包");
        CHECK(!ctx.input_pending(), "G2) 全部取完：缓冲区空");
        CHECK_EQ(ctx.queued_input_packets(), 0u, "G3) 排队整包数归零");
        std::cout << "  [G] 多线程写 / 单线程读 通过\n";
    }

    std::cout << "scenario_116 PASS（输入缓冲区 FIFO：提交成功序 = 解析序 = 登场序；多余包留存；"
                 "同方重复被拒；首回合房主优先不变）" << std::endl;
    return 0;
}
