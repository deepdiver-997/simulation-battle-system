#ifndef ICONTROLBLOCK_H
#define ICONTROLBLOCK_H

// FSM 与 IO 之间的**唯一**契约。
//
// 历史教训：这个头文件原来同时装着三样东西 —— FSM 的 IO 抽象、具体的 asio 控制块实现、
// 以及线协议结构（MessageHeader / Command / build_message）。结果"FSM 的 IO 抽象"被
// asio 类型和线格式同时绑死：想换传输层就得连 FSM 的头一起改。
//
// FSM 调用下面的三个 I/O 方法，线协议在 include/server/protocol.h，具体实现在
// server 层（Room）。私有同步控制器另可提供不经过 I/O 的单步结果存储。

#include <memory>
#include <string>

class BattleContext;
class BattleFsm;

class IControlBlock {
public:
    virtual ~IControlBlock() = default;

    // FSM 需要输入：把 ctx 记为"等待输入"。数据到达后由控制块再次 post fsm->run(ctx)。
    // FSM 只在输入缓冲区空时调用它（ctx->input_pending() == false）。
    // 契约：控制块用 ctx->push_input 写入输入后负责再 post fsm->run(ctx)；唤醒时缓冲区里
    // 排着几个包，FSM 就按写入顺序解析几个。进到这里时缓冲区可能刚被别的线程写入——
    // 控制块要复查并自己补一次 post，别把这声唤醒丢了（见 Room::wait_for_input）。
    virtual void wait_for_input(BattleContext* ctx) = 0;

    // 给 player_id 发输入错误。FSM 自己继续读队列或回到等待输入，不靠发送完成来推进。
    // 实现方负责把裸文本包成协议帧 —— 裸文本直接写进流会破坏长度前缀成帧。
    virtual void async_write(int player_id, const std::string& data,
                             BattleContext* ctx, BattleFsm* fsm) = 0;

    // FSM 交出控制权（等待输入 / 单步停住 / 战斗结束）。
    // 控制块在**这里**把本次推进产生的事件带、快照、待输入提示发给客户端。
    //
    // 为什么输出集中在这一个时点：FSM 一次 run 可能连续推进几十个状态（一个回合 41 个时点），
    // 逐状态往外发既没意义又会让客户端半路渲染。让客户端拿到"这一段的完整过程 +
    // 结束时的权威状态"，再自己决定怎么播 —— 播哪些、怎么过渡是渲染层的事。
    virtual void on_fsm_paused(BattleContext* ctx) = 0;

    // Opaque, privately owned step data. Synchronous controls may keep one
    // latest payload; nullptr clears it, and taking it empties the slot.
    // The slot is not battle state and must not be copied into clones.
    class StepPayload {
    public:
        virtual ~StepPayload() = default;
        StepPayload(const StepPayload&) = delete;
        StepPayload& operator=(const StepPayload&) = delete;
    protected:
        StepPayload() = default;
        StepPayload(StepPayload&&) noexcept = default;
        StepPayload& operator=(StepPayload&&) noexcept = default;
    };
    virtual void store_step_payload(std::unique_ptr<StepPayload>) noexcept {}
    virtual std::unique_ptr<StepPayload> take_step_payload() noexcept { return {}; }
};

#endif  // ICONTROLBLOCK_H
