#ifndef SERVER_ROOM_H
#define SERVER_ROOM_H

// Room = 一场对局。**同时就是 FSM 的 IControlBlock 实现**。
//
// 为什么是这种形状（而不是"一个连接一个控制块"）：
//   - 对局的推进、等待输入、输出序列化都发生在 Room 里，与"有几个连接"无关；
//   - 单一连接驱动双方（solo）和双人各占一座（pvp）**只在座位数和"谁能动哪个玩家"
//     上不同**，其余代码完全共用。加 pvp 时加的是撮合层，不是重写对局层；
//   - 于是"单 socket 多 uuid 多对局"那套 waiting_uuid_ / pending_inputs_ / 按 uuid
//     路由的结构全部消失 —— 那套复杂度只服务于"一个连接里塞多局"，本次不需要。
//
// 线程模型：
//   - FSM 在 battle_pool 线程上跑（wait_for_input / async_write / on_fsm_paused 都在该线程）；
//   - 客户端命令在 reactor 线程上到达（submit_action 等）；
//   - 两边共用的状态（waiting_ / last_*）由 mu_ 保护，临界区都很短。
//
// 输入通路（2026-12-21 输入顺序线）：客户端的包直接写进 ctx 的输入缓冲区——那是一个
// 按写入顺序逐包解析的 FIFO（BattleContext::push_input），Room 不再按人排队、也不再
// 区分"轮到谁"。FSM 在等输入的时点每次取队首一包，所以双方中切的登场先后取决于
// **提交成功的先后**。每写完一个包就尝试让 FSM 续跑；FSM 正在跑时不多投，它回到
// 等输入处会自己复查缓冲区（wait_for_input），不会丢唤醒。
//   - 多出来的包不报错，留在缓冲区下次接着用；
//   - 坏包由 FSM 报错并消费（非法动作 / 该方本窗口已交过）；
//   - INPUT_REQUIRED 仍一次只提示当前操作方（current_player_id_ / 倒下的一方）——
//     提示是"催一下"，不是"许可"：没被提示的一方提前交的包照样按到达顺序受理。

#include <fsm/battle_clone.h>
#include <fsm/iControlBlock.h>

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <entities/pet_factory.h>
#include <server/protocol.h>
#include <thread_pool/thread_pool_base.h>

// 内核类型在全局命名空间。
class BattleContext;
class BattleFsm;

namespace server {

// 本层类型要在自己的命名空间里前向声明 —— 放到全局去的话 SessionPtr 会变成
// shared_ptr<::Session>，与 session.h 里的 shared_ptr<server::Session> 冲突。
class Session;

using SessionPtr = std::shared_ptr<Session>;

class Room : public IControlBlock, public BattleCloneControl, public std::enable_shared_from_this<Room> {
public:
    Room(int match_id, std::shared_ptr<ThreadPoolBase> battle_pool, int seat_count);
    ~Room() override;

    Room(const Room&) = delete;
    Room& operator=(const Room&) = delete;

    int match_id() const { return match_id_; }
    int seat_count() const { return seat_count_; }
    bool solo() const { return seat_count_ == 1; }

    // ── 座位 ──
    // 把连接放入座位。座位已被占或越界返回 false。
    bool attach_seat(int seat, const SessionPtr& session);
    // 连接断开：腾出座位。对局不在这里销毁 —— 由 BattleService 在"一个座位都不剩"时回收。
    void detach_seat(int seat);
    int attached_seat_count() const;
    bool has_any_seat() const;

    // ── 阵容与开局 ──
    // solo：一次提交双方阵容（request.side1 / side2）。
    bool submit_lineup(const BattleCreateRequest& request, std::string& err);
    // pvp：每个座位提交**自己那一边**，落到自己对应的边；两边齐了才开局。
    bool submit_side(int seat, const std::array<BattlePetMessage, 6>& party, std::string& err);

    bool battle_started() const;
    bool ready_to_start() const;

    // ── 客户端命令（reactor 线程）──
    // 提交动作。seat 是提交者座位，robot 是要操作的玩家。非法输入回 ERROR 给该座位。
    void submit_action(int seat, int robot, int action_type, int index);

    void set_step_mode(bool on);
    void toggle_breakpoint(int state_id);
    // 调试手术（二期）：payload 是 JSON {"ops":[...]}（白名单操作集）。
    // 仅在 FSM 泊车（等输入）时执行；执行时持 context run_mutex 与推进任务互斥。
    // 回帧 DEBUG_MUTATE：{"ok":bool,"notes":[...]}/{"ok":false,"error":...}。
    void debug_mutate(const std::string& payload);
    std::string state_json();
    std::string full_state_json();
    // 合法性动作集 JSON。player < 0 → 用"当前等着输入的那个玩家"。
    std::string legal_actions_json(int player);
    int current_state() const;
    bool is_waiting_for_input() const;
    int waiting_player() const;

    // In-process diagnostics only; never dispatched by Session.
    enum class ShadowState { Off, Active, Cancelling, Completed, Cancelled, Diverged };
    struct ShadowReport {
        ShadowState state = ShadowState::Off;
        std::uint64_t compared = 0;
        std::string reason;
        std::string snapshot;
    };
    bool start_shadow(std::string& error);
    bool cancel_shadow();
    ShadowReport shadow_report() const;

    // ── IControlBlock（battle_pool 线程）──
    void wait_for_input(BattleContext* ctx) override;
    void async_write(int player_id, const std::string& data, BattleContext* ctx,
                     BattleFsm* fsm) override;
    void on_fsm_paused(BattleContext* ctx) override;

    // 座位 → 玩家。solo：seat0 同时驱动玩家 0/1；pvp：seat i 只驱动玩家 i。
    int seat_for_player(int player) const { return solo() ? 0 : player; }
    bool seat_owns_player(int seat, int player) const {
        if (seat < 0 || seat >= seat_count_ || player < 0 || player > 1) {
            return false;
        }
        return solo() || seat == player;
    }

private:
    // 条件满足（座位满 + 两边阵容齐）就建队开局。
    // 建队走 SQLite 且可能抛，所以整个动作在锁外做、失败可回滚。
    bool try_start_battle(std::string& err);

    void post_run();
    void run_posted();
    bool clone_source_certified(const BattleContext&, const BattleFsm&) const noexcept override;
    bool stop_shadow_locked(std::string reason);
    // 弃局 / 终局：丢掉还没轮到解析的输入（ctx 缓冲区 + undigested_inputs_）。调用方持 mu_。
    void discard_inputs_locked();
    void compare_shadow_at_pause(const BattleContext& ctx);
    void send_frame_to_all_seats(const std::string& frame);
    void send_frame_to_player(int player, const std::string& frame);
    void send_error_to_seat(int seat, const std::string& text);
    int attached_seat_count_locked() const;
    bool sides_ready_locked() const;
    // 该谁操作（选技能期 = current_player_id_；死亡换宠期 = 场上精灵倒了的那一方）。
    int resolve_acting_player(const BattleContext* ctx) const;
    // 发送 BATTLE_OVER（幂等：一局只报一次）。
    void finish_battle(BattleContext& ctx, const std::string& reason);

    const int match_id_;
    const int seat_count_;
    std::shared_ptr<ThreadPoolBase> battle_pool_;
    std::shared_ptr<BattleFsm> fsm_;

    mutable std::mutex mu_;
    // **同一房间的 FSM 推进串行化**（2026-09-30 崩溃修复）：post_run 投给共享线程池，
    // 无按房间串行化时两次快速提交会被不同 worker 并发执行 fsm_->run(context_)——
    // BattleContext（RuleCenter 票池等）被多线程同时读写 → 堆损坏 → 死亡选择期 abort
    // （ASAN 实证：container-overflow，T3 写 T4 分配的票池）。每次推进持锁全程。
    mutable std::mutex run_mutex_;
    std::array<SessionPtr, 2> seats_;
    // 已写进 ctx 输入缓冲区、尚未确认被解析的包（按写入顺序，受 mu_ 保护）。
    // 只服务影子对账：FSM 一次推进可能连解析好几个包，Room 事后靠
    // "还在缓冲区里的个数" 反推这一轮解析掉了队首的哪几个，再按同序回放给影子。
    // 没挂影子时不写此队列；实际输入始终只有 ctx 里的那一份。
    std::deque<std::array<std::int32_t, 4>> undigested_inputs_;
    std::size_t queued_runs_ = 0;
    bool abandoned_ = false;
    bool waiting_ = false;
    int waiting_player_ = -1;

    bool battle_started_ = false;
    bool battle_finished_reported_ = false;
    BattleCreateRequest lineup_;
    bool side_received_[2] = {false, false};

    // on_fsm_paused 去重：run() 可能被重复唤醒，此时不该重复发同一份带子。
    int last_reported_seq_ = -1;
    int last_reported_waiting_player_ = -2;

    // mu_ protects the diagnostic report and shadow ownership. A running
    // comparison borrows the branch until it publishes at a safe boundary.
    std::unique_ptr<BattleCloneBranch> shadow_;
    ShadowReport shadow_report_;
    bool shadow_replaying_ = false;
    // Worker-local while run_mutex_ is held, including FSM callbacks.
    std::vector<std::string> source_input_errors_;
    // Read by clone certification only under the source context lock.
    bool clone_lease_ = false;

    // BattleContext 由 Room 独占持有，FSM 只拿裸指针（沿用原有所有权约定）。
    std::unique_ptr<BattleContext> context_;
};

}  // namespace server

#endif  // SERVER_ROOM_H
