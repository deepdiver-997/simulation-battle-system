#include <cstdint>
#include <server/room.h>

#include <fsm/battleContext.h>
#include <fsm/battleFsm.h>
#include <fsm/battle_mutate.h>
#include <server/output_json.h>
#include <server/session.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace server {
namespace {

void log_room(const char* level, int match_id, const std::string& msg) {
    std::printf("[%s] [match %d] %s\n", level, match_id, msg.c_str());
    std::fflush(stdout);
}

}  // namespace

Room::Room(int match_id, std::shared_ptr<ThreadPoolBase> battle_pool, int seat_count)
    : match_id_(match_id),
      seat_count_(seat_count == 1 ? 1 : 2),
      battle_pool_(std::move(battle_pool)) {
    // 池归 Room（server 层执行资源）：战斗任务在 Room::post 到池上跑；
    // FSM 不持执行资源（battleFsm.h 注），只是被 Room 驱动的状态处理函数集合。
    fsm_ = std::make_shared<BattleFsm>(true);
}

Room::~Room() = default;

// ---------------------------------------------------------------- 座位管理

int Room::attached_seat_count_locked() const {
    int n = 0;
    for (int i = 0; i < seat_count_; ++i) {
        if (seats_[i]) {
            ++n;
        }
    }
    return n;
}

int Room::attached_seat_count() const {
    std::lock_guard<std::mutex> lk(mu_);
    return attached_seat_count_locked();
}

bool Room::attach_seat(int seat, const SessionPtr& session) {
    if (seat < 0 || seat >= seat_count_ || !session) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (abandoned_ || seats_[seat]) {
            return false;  // 房间已关或座位已被占
        }
        seats_[seat] = session;
    }

    {
        const std::string payload = room_info_to_json(match_id_, seat, seat_count_, solo());
        session->send_frame(proto::build_frame(proto::Command::ROOM_INFO,
                                              static_cast<std::uint32_t>(match_id_), payload));
    }
    log_room("INFO", match_id_, "seat " + std::to_string(seat) + " attached");

    // 座位满了、阵容也收到了 → 开局。pvp 就靠这一步"等第二个人坐进第二座"。
    std::string err;
    try_start_battle(err);
    if (!err.empty()) {
        send_error_to_seat(seat, err);
    }
    return true;
}

void Room::detach_seat(int seat) {
    if (seat < 0 || seat >= seat_count_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        seats_[seat].reset();
        if (battle_started_ && attached_seat_count_locked() == 0) {
            abandoned_ = true;
            waiting_ = false;
            waiting_player_ = -1;
            discard_inputs_locked();
            stop_shadow_locked("last_seat_disconnected");
        }
    }
    log_room("INFO", match_id_, "seat " + std::to_string(seat) + " detached");
}

bool Room::has_any_seat() const {
    std::lock_guard<std::mutex> lk(mu_);
    return attached_seat_count_locked() > 0;
}

bool Room::ready_to_start() const {
    std::lock_guard<std::mutex> lk(mu_);
    return sides_ready_locked() && attached_seat_count_locked() == seat_count_;
}

bool Room::battle_started() const {
    std::lock_guard<std::mutex> lk(mu_);
    return battle_started_;
}

bool Room::sides_ready_locked() const {
    // solo 与 pvp 判据相同：两边阵容都要有。
    // 差别只在"谁置的标志"—— solo 由 submit_lineup 一次置两个，pvp 由两个座位各置一个。
    return side_received_[0] && side_received_[1];
}

// ---------------------------------------------------------------- 开局

// 建队可能在数据层抛（精灵/技能查不到）。抛了必须回滚成"还没开局"，
// 让客户端改了阵容重新提交，而不是把半死的房间留在表里。
bool Room::try_start_battle(std::string& err) {
    err.clear();
    BattleCreateRequest lineup;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (battle_started_ || !sides_ready_locked()) {
            return false;  // 阵容还没齐
        }
        if (attached_seat_count_locked() != seat_count_) {
            return false;  // 等对手坐进来
        }
        lineup = lineup_;
    }

    // 建队必须在锁外：create_robot 会查 SQLite、构造技能与魂印，耗时且可能抛。
    std::unique_ptr<BattleContext> fresh;
    try {
        SeerRobot robots[2] = {
            SeerRobotFactory::create_robot(lineup.side1, lineup.medicines[0],
                                           lineup.equip_item_ids[0]),
            SeerRobotFactory::create_robot(lineup.side2, lineup.medicines[1],
                                           lineup.equip_item_ids[1]),
        };
        fresh.reset(new BattleContext(this, robots, lineup.pvp_battle,
                                      static_cast<unsigned int>(match_id_)));
        // boss 挑战对局（2026-09-26 "boss 有效"线）：开关注入 context，
        // 魂印程序注册口按节点 boss_invalid 标签过滤。
        fresh->is_boss_challenge = lineup.boss_challenge;
        // 双背包快照（精灵王线）：待命背包进 context（只读），空 = 直开对局（待命 6 格全空）。
        // 装配期旗标按 id 走 PetFactory 判定——待命背包与出战背包同构（静态 6+6），
        // 战斗创建时定死，故出战侧的装配期判定对待命 id 同样成立。
        for (int side = 0; side < 2; ++side) {
            const auto& ids = lineup.standby_pet_ids[side];
            if (!ids.empty()) {
                fresh->standby_initialized = true;
                for (std::size_t i = 0; i < ids.size() && i < 6; ++i) {
                    fresh->standby_pet_ids[side][i] = ids[i];
                    fresh->standby_is_spirit_king[side][i] =
                        PetFactory::pet_is_spirit_king(ids[i]);
                    fresh->standby_hp_consume_kit[side][i] =
                        PetFactory::pet_has_hp_consume_kit(ids[i]);
                }
            }
        }
    } catch (const std::exception& ex) {
        std::lock_guard<std::mutex> lk(mu_);
        side_received_[0] = false;  // 回滚：允许改了阵容重新提交
        side_received_[1] = false;
        err = std::string("failed to build teams: ") + ex.what();
        log_room("ERROR", match_id_, err);
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(mu_);
        if (battle_started_ || attached_seat_count_locked() != seat_count_) {
            return false;  // 建队期间已有并发开局或座位断开。
        }
        context_ = std::move(fresh);
        context_->uuid = static_cast<unsigned int>(match_id_);
        // 事件带默认关闭（71 个场景用例零开销）；服务端对局显式打开。
        context_->enable_tape(true);
        battle_started_ = true;
        // 新对局：上一次的"已上报序号"作废。
        last_reported_seq_ = -1;
        last_reported_waiting_player_ = -2;
    }

    log_room("INFO", match_id_, "battle started, seats=" + std::to_string(seat_count_));

    // 首次推进：从 GAME_START 一路跑到第一次需要输入（或直接结束）。
    post_run();
    return true;
}

bool Room::submit_lineup(const BattleCreateRequest& request, std::string& err) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (battle_started_) {
            err = "battle already started";
            return false;
        }
        if (side_received_[0] || side_received_[1]) {
            err = "lineup already submitted";
            return false;
        }
        // solo 语义：一次给双方。pvp 下若要各自提交，走 submit_side。
        lineup_ = request;
        side_received_[0] = true;
        side_received_[1] = true;
    }
    const bool started = try_start_battle(err);
    if (!started) {
        err.clear();  // 等对手不算错误：已受理
    }
    return true;
}

bool Room::submit_side(int seat, const std::array<BattlePetMessage, 6>& party, std::string& err) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (battle_started_) {
            err = "battle already started";
            return false;
        }
        if (seat < 0 || seat >= seat_count_) {
            err = "bad seat";
            return false;
        }
        if (side_received_[seat]) {
            err = "side already submitted for your seat";
            return false;
        }
        if (solo()) {
            err = "solo room takes both sides at once (submit_lineup)";
            return false;
        }
        if (seat == 0) {
            lineup_.side1 = party;
        } else {
            lineup_.side2 = party;
        }
        side_received_[seat] = true;
    }
    const bool started = try_start_battle(err);
    if (!started) {
        err.clear();
    }
    return true;
}

// ---------------------------------------------------------------- 输入

// 该谁操作。"选技能期"看 current_player_id_；"死亡换宠期"看谁的场上精灵倒了
// （理由见 legal_actions.cpp 的同名注释 —— 用错判据会让对局永远打不完）。
int Room::resolve_acting_player(const BattleContext* ctx) const {
    if (ctx == nullptr) {
        return -1;
    }
    if (ctx->currentState != State::CHOOSE_AFTER_DEATH) {
        return ctx->current_player_id_;
    }
    auto on_stage_dead = [ctx](int side) {
        const int slot = ctx->on_stage[side];
        if (slot < 0 || slot >= 6) {
            return false;
        }
        return ctx->seerRobot[side].elfPets[slot].hp() <= 0;
    };
    const bool dead0 = on_stage_dead(0);
    const bool dead1 = on_stage_dead(1);
    if (dead0 && !dead1) {
        return 0;
    }
    if (dead1 && !dead0) {
        return 1;
    }
    // 两边都倒：先让引擎当前指定的那个换；都没倒（不该发生）也退回引擎值。
    return ctx->current_player_id_;
}

void Room::discard_inputs_locked() {
    // 弃局 / 终局：缓冲区里没轮到解析的包一并作废。调用方持 mu_；这里再取
    // input_mutex（锁序：input_mutex 永远最内层）。此刻可能还有一包正被 FSM 解析，
    // 那一包不归这里管——run_posted 的收尾自会因 abandoned_/finished_ 直接返回。
    if (context_) context_->clear_input();
    undigested_inputs_.clear();
}

void Room::post_run() {
    // The queued task owns the Room until it either runs or is discarded.
    auto self = shared_from_this();
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (abandoned_ || battle_finished_reported_) return;
        ++queued_runs_;
    }
    try {
        battle_pool_->post([self] { self->run_posted(); });
    } catch (...) {
        std::lock_guard<std::mutex> lk(mu_);
        --queued_runs_;
        throw;
    }
}

void Room::run_posted() {
    std::lock_guard<std::mutex> run_lk(run_mutex_);
    BattleContext* ctx = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu_);
        --queued_runs_;
        if (!context_ || abandoned_ || battle_finished_reported_) return;
        ctx = context_.get();
        // 输入早就在 ctx 的缓冲区里了（submit_action 写的）；这里只清掉上一轮的错误留痕。
        source_input_errors_.clear();
    }
    try {
        fsm_->run(ctx);
    } catch (...) {
        std::lock_guard<std::mutex> lk(mu_);
        stop_shadow_locked("source_exception");
        throw;
    }
    // Worker-local：run_mutex_ 仍持有着，别的推进任务进不来。
    source_input_errors_.clear();
}

// 提交动作：校验 → 写进 ctx 的输入缓冲区 → FSM 若正等着输入就投一次推进。
//
// 不看"轮到谁"（2026-12-21 输入顺序线）。以前只把当前操作者的包送去推进、另一方的包
// 按人排队等轮到——而每个回合开始操作者都重置为 0，结果是 0 号的输入永远先被解析，
// "第二回合起双方中切按提交顺序" 只在单线程 harness 里成立。现在谁的包先写进缓冲区
// 谁先被受理。
void Room::submit_action(int seat, int robot, int action_type, int index) {
    std::string err;
    bool need_post = false;

    {
        std::lock_guard<std::mutex> lk(mu_);

        const int max_index = (action_type == static_cast<int>(proto::ActionType::CHOOSE_PET)) ? 6
            : (action_type == static_cast<int>(proto::ActionType::NONE)) ? 1 : 5;
        if (!battle_started_ || context_ == nullptr) {
            err = "battle not started";
        } else if (!seat_owns_player(seat, robot)) {
            err = "your seat cannot act for player " + std::to_string(robot);
        } else if (abandoned_ || battle_finished_reported_) {
            err = "battle is closed";
        } else if (action_type < 0 || action_type > 3) {
            err = "bad action type";
        } else if (action_type == static_cast<int>(proto::ActionType::NONE)
                   ? (index != 0)
                   : (index < 0 || index >= max_index)) {
            err = "bad action index";
        } else {
            // 写进 ctx 的输入缓冲区（持 mu_ 再取 input_mutex：锁序见 battleContext.h）。
            // 同一方连交、提前交、被拒后重交都照收不拒——重复的包由 FSM 在解析时
            // 以 "action already submitted" 报错并消费，不会漂到下一个窗口。
            const std::string packet = proto::build_fsm_input(robot, action_type, index);
            context_->push_input(packet.data());
            if (shadow_report_.state == ShadowState::Active) {
                undigested_inputs_.push_back({robot, action_type, index, 0});
            }
            if (waiting_) {
                waiting_ = false;
                waiting_player_ = -1;
                need_post = true;
            }
            // 没在等 = FSM 正在跑或已有推进任务在排队：不多投。它回到等输入处会自己
            // 复查缓冲区（wait_for_input），发现还有包就自己补投，不会丢唤醒。
        }
    }

    if (!err.empty()) {
        send_error_to_seat(seat, err);
        return;
    }
    if (need_post) {
        post_run();
    }
}

void Room::wait_for_input(BattleContext* ctx) {
    bool need_post = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (abandoned_ || battle_finished_reported_) return;
        // FSM 判定"需要输入"之后、拿到 mu_ 之前，可能有包刚写进缓冲区。那一刻提交方
        // 看到还没在等、没有投推进——所以这里必须复查：有包就不真等，自己补投一次。
        // 与 submit_action 同在 mu_ 上排定，两种交错必居其一，不存在丢唤醒的窗口。
        if (ctx->input_pending()) {
            need_post = true;
        } else {
            waiting_ = true;
            waiting_player_ = resolve_acting_player(ctx);
            if (waiting_player_ < 0 || waiting_player_ > 1) {
                return;  // 引擎给了异常值：不派发，交给下一次 wait_for_input 收敛
            }
        }
    }

    if (need_post) {
        post_run();
    }
}

void Room::async_write(int player_id, const std::string& data, BattleContext*, BattleFsm*) {
    // FSM 会继续解析队首，队列空了才会等输入；回错误帧不需要额外投递。
    {
        std::lock_guard lk(mu_);
        if (shadow_report_.state == ShadowState::Active) source_input_errors_.push_back(data);
    }
    send_frame_to_player(
        player_id,
        proto::build_frame(proto::Command::CMD_ERROR, static_cast<std::uint32_t>(match_id_), data));
}

// ---------------------------------------------------------------- 影子诊断

bool Room::clone_source_certified(const BattleContext& ctx, const BattleFsm& fsm) const noexcept {
    return clone_lease_ && context_.get() == &ctx && fsm_.get() == &fsm;
}

bool Room::start_shadow(std::string& error) {
    std::unique_lock run_lk(run_mutex_, std::try_to_lock);
    if (!run_lk) {
        error = "room is advancing";
        return false;
    }
    BattleContext* ctx = nullptr;
    {
        std::lock_guard lk(mu_);
        ctx = context_.get();
    }
    if (!ctx) {
        error = "battle not started";
        return false;
    }
    std::lock_guard ctx_lk(ctx->run_mutex);
    std::lock_guard lk(mu_);
    if (shadow_) {
        error = "room already has a shadow";
        return false;
    }
    if (abandoned_ || battle_finished_reported_ || !waiting_ || !ctx->need_input() ||
        queued_runs_ != 0 || !undigested_inputs_.empty() ||
        !ctx->tape_.samples().empty()) {
        error = "room is not at a quiet input pause";
        return false;
    }

    clone_lease_ = true;
    struct ReleaseLease {
        bool& active;
        ~ReleaseLease() { active = false; }
    } release{clone_lease_};
    auto fork = BattleClone::owned_at_decision(*ctx, error);
    if (!fork) return false;
    shadow_report_ = {ShadowState::Active, 0, {}, fork->context().getFullStateJson()};
    shadow_ = std::move(fork);
    return true;
}

bool Room::stop_shadow_locked(std::string reason) {
    if (shadow_report_.state != ShadowState::Active) return false;
    shadow_report_.reason = std::move(reason);
    undigested_inputs_.clear();
    shadow_report_.state = shadow_replaying_ ? ShadowState::Cancelling : ShadowState::Cancelled;
    if (!shadow_replaying_) shadow_.reset();
    return true;
}

bool Room::cancel_shadow() {
    std::lock_guard lk(mu_);
    return stop_shadow_locked("manual");
}

Room::ShadowReport Room::shadow_report() const {
    std::lock_guard lk(mu_);
    return shadow_report_;
}

void Room::compare_shadow_at_pause(const BattleContext& ctx) {
    // 这一轮推进实际解析掉的包 = 写进过缓冲区的包里、现已不在缓冲区的那一段队首。
    // FSM 一次推进可能连解析好几个包（双方都提前交、或包在本轮推进中途才写进来），
    // 所以把这一轮的包**按同序全部**回放给影子后只比对一次终态——逐包比对没有意义：
    // 主线在"两包之间"的中间态外界看不到。
    std::vector<std::array<std::int32_t, 4>> digested;
    BattleCloneBranch* fork = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (shadow_report_.state != ShadowState::Active) return;
        const std::size_t queued_now = ctx.queued_input_packets();  // 持 mu_ 再取 input_mutex
        const std::size_t parsed =
            undigested_inputs_.size() - std::min(undigested_inputs_.size(), queued_now);
        if (parsed == 0) return;  // 开局推进 / 无包的重试唤醒：没有东西可对账
        digested.assign(undigested_inputs_.begin(),
                        undigested_inputs_.begin() + static_cast<std::ptrdiff_t>(parsed));
        undigested_inputs_.erase(undigested_inputs_.begin(),
                                 undigested_inputs_.begin() + static_cast<std::ptrdiff_t>(parsed));
        shadow_replaying_ = true;
        fork = shadow_.get();
    }

    std::string snapshot;
    std::string difference;
    try {
        std::vector<std::string> replay_errors;
        for (const auto& packet : digested) {
            auto replay = fork->replay_room_input(std::string_view(
                reinterpret_cast<const char*>(packet.data()), sizeof(packet)));
            if (!replay.ok) replay_errors.push_back(std::move(replay.error));
        }
        if (source_input_errors_ != replay_errors) {
            difference = "input errors differ";
        } else {
            const BattleCloneResult ok{true, {}};
            difference = compare_battle_mirror_step(ctx, fork->context(), ok, ok,
                                                    /*include_pending_input=*/false);
        }
        snapshot = fork->context().getFullStateJson();
        fork->context().tape_.clear_delivered();
    } catch (const std::exception& ex) {
        difference = std::string("shadow step threw: ") + ex.what();
    } catch (...) {
        difference = "shadow step threw an unknown exception";
    }

    std::lock_guard lk(mu_);
    shadow_replaying_ = false;
    if (!snapshot.empty()) shadow_report_.snapshot = std::move(snapshot);
    if (shadow_report_.state == ShadowState::Cancelling) {
        shadow_report_.state = ShadowState::Cancelled;
    } else if (!difference.empty()) {
        shadow_report_.state = ShadowState::Diverged;
        shadow_report_.reason = "input " + std::to_string(shadow_report_.compared + 1) + ": " + difference;
    } else {
        shadow_report_.compared += digested.size();
        if (ctx.currentState == State::FINISHED) {
            shadow_report_.state = ShadowState::Completed;
            shadow_report_.reason = "normal";
        }
    }
    if (shadow_report_.state != ShadowState::Active) {
        undigested_inputs_.clear();
        shadow_.reset();
    }
}

// ---------------------------------------------------------------- 输出

void Room::send_frame_to_all_seats(const std::string& frame) {
    std::array<SessionPtr, 2> snapshot;
    {
        std::lock_guard<std::mutex> lk(mu_);
        snapshot = seats_;
    }
    for (auto& s : snapshot) {
        if (s) {
            s->send_frame(frame);
        }
    }
}

void Room::send_frame_to_player(int player, const std::string& frame) {
    if (player < 0 || player > 1) {
        return;
    }
    SessionPtr target;
    {
        std::lock_guard<std::mutex> lk(mu_);
        target = seats_[seat_for_player(player)];
    }
    if (target) {
        target->send_frame(frame);
    }
}

void Room::send_error_to_seat(int seat, const std::string& text) {
    SessionPtr target;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (seat >= 0 && seat < seat_count_) {
            target = seats_[seat];
        }
    }
    if (target) {
        target->send_frame(proto::build_frame(proto::Command::CMD_ERROR,
                                              static_cast<std::uint32_t>(match_id_), text));
    }
}

void Room::on_fsm_paused(BattleContext* ctx) {
    if (ctx == nullptr) {
        return;
    }
    compare_shadow_at_pause(*ctx);  // Before the ordinary delivery drains the source tape.

    const int seq = ctx->tape_.next_seq();
    int waiting_player = -1;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (abandoned_) return;
        // 去重：run() 可能被重复唤醒（重复 post、async_write 之后的续跑），
        // 此时既没有新采样、等待方也没变，不该把同一份带子再发一遍。
        if (waiting_) {
            waiting_player = waiting_player_;
        }
        if (seq == last_reported_seq_ && waiting_player == last_reported_waiting_player_) {
            return;
        }
        last_reported_seq_ = seq;
        last_reported_waiting_player_ = waiting_player;
    }

    // 1) 事件带：这一轮推进里每个时点一条采样，按 seq 有序。
    const auto& samples = ctx->tape_.samples();
    if (!samples.empty()) {
        const std::string payload = tape_to_json(match_id_, samples);
        if (!payload.empty()) {
            send_frame_to_all_seats(proto::build_frame(
                proto::Command::TAPE, static_cast<std::uint32_t>(match_id_), payload));
        }
        ctx->tape_.clear_delivered();
    }

    // 2) 结束 或 该谁操作了。
    if (ctx->currentState == State::FINISHED) {
        finish_battle(*ctx, "normal");
        return;
    }

    if (waiting_player < 0) {
        return;
    }

    // ⚠️ 引擎死路兜底：正在等输入，但该玩家一个合法动作都没有。
    //
    // 历史触发场景：一方 6 只精灵全灭后，FSM 停在"死后选择"要求换宠，而没有任何
    // 可换的精灵 —— 永久卡住。**根因已修**（2026-10-01 死切/终局改造 D4/D5）：
    // 死亡漏斗完成即评估终局（evaluate_battle_end），全灭直达 FINISHED，
    // 不再进入死切等待。本兜底保留为安全网：未知形态的死路仍按"引擎缺口"响铃收场，
    // 不把玩家挂死。
    const LegalActions legal = compute_legal_actions(*ctx, waiting_player);
    if (!has_any_legal_action(legal)) {
        // 入队后 compute_legal_actions 可能刚好看到“未等待”，这不是引擎死路。
        {
            std::lock_guard lk(mu_);
            if (!waiting_ || ctx->input_pending()) return;
        }
        log_room("ERROR", match_id_,
                 std::string("引擎卡死：等待玩家 ") + std::to_string(waiting_player) +
                     " 在「" + state_name_cn(ctx->currentState) +
                     "」操作，但没有任何合法动作（该方精灵是否已全灭？）。"
                     "服务端兜底结束本局 —— 这是引擎缺口，不是正常结束。");
        finish_battle(*ctx, "engine_no_legal_action");
        return;
    }

    // 快照 + 合法动作集一起给：客户端收到这一条就能立刻渲染，且只给出合法按钮。
    const std::string payload =
        input_required_to_json(match_id_, *ctx, waiting_player, ctx->getStateJson());
    {
        std::lock_guard lk(mu_);
        if (!waiting_) return;
    }
    send_frame_to_player(waiting_player, proto::build_frame(
        proto::Command::INPUT_REQUIRED, static_cast<std::uint32_t>(match_id_), payload));

    // 谁在什么时候被等 —— 联调时最常问的就是这个，值得留痕（带 match 前缀便于过滤）。
    log_room("INFO", match_id_,
             std::string("等待玩家 ") + std::to_string(waiting_player) + " 操作（回合 " +
                 std::to_string(ctx->roundCount) + "，" + state_name_cn(ctx->currentState) + "）");
}

void Room::finish_battle(BattleContext& ctx, const std::string& reason) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (battle_finished_reported_ || abandoned_) {
            return;  // 只报一次；空房间不再发包。
        }
        battle_finished_reported_ = true;
        waiting_ = false;
        waiting_player_ = -1;
        discard_inputs_locked();
        stop_shadow_locked("source_finished:" + reason);
    }
    const std::string payload = battle_over_to_json(match_id_, ctx, ctx.getStateJson(), reason);
    send_frame_to_all_seats(proto::build_frame(proto::Command::BATTLE_OVER,
                                              static_cast<std::uint32_t>(match_id_), payload));
    log_room("INFO", match_id_, "battle finished (" + reason + ")");
}

// ---------------------------------------------------------------- 调试/查询

void Room::set_step_mode(bool on) {
    {
        std::lock_guard run_lk(run_mutex_);
        std::lock_guard lk(mu_);
        if (context_ == nullptr) {
            return;
        }
        stop_shadow_locked("debug_step_mode");
        context_->debug_step_mode = on;
    }
    // 开/关单步后立刻推一步，客户端不必再手动催一次。投递放在锁外。
    post_run();
}

void Room::toggle_breakpoint(int state_id) {
    std::lock_guard run_lk(run_mutex_);
    std::lock_guard lk(mu_);
    if (context_ == nullptr) {
        return;
    }
    stop_shadow_locked("debug_breakpoint");
    auto& bps = context_->breakpoints;
    if (bps.count(state_id)) {
        bps.erase(state_id);
    } else {
        bps.insert(state_id);
    }
}

int Room::current_state() const {
    std::lock_guard run_lk(run_mutex_);
    std::lock_guard lk(mu_);
    return context_ == nullptr ? -999 : static_cast<int>(context_->currentState);
}

// ---------------------------------------------------------------- 调试手术（二期）

// 白名单操作集：客户端不能裸写 context（会把免死/复活/清除时点等不变量改破），
// 只发具名操作，由 battle_mutate 走引擎存储与校验落地。
// 执行窗口 = FSM 泊车（waiting_）：battle 单线程泊车时无引擎活动，持 run_mutex
// 与可能的推进任务互斥后改状态是安全的——这正是场景测试"CHOOSE 停泊期直调
// 原语"的同一姿势。推进中拒绝而不是排队：注入语义要求"此刻"，排队会埋雷。
void Room::debug_mutate(const std::string& payload) {
    const auto reply = [this](const std::string& body) {
        send_frame_to_all_seats(proto::build_frame(
            proto::Command::DEBUG_MUTATE, static_cast<std::uint32_t>(match_id_), body));
    };

    nlohmann::json doc;
    try {
        doc = nlohmann::json::parse(payload);
    } catch (const std::exception& ex) {
        reply(std::string("{\"ok\":false,\"error\":\"bad json: ") + ex.what() + "\"}");
        return;
    }
    if (!doc.is_object() || !doc.contains("ops") || !doc["ops"].is_array()) {
        reply("{\"ok\":false,\"error\":\"expected {\\\"ops\\\": [...]}}\"}");
        return;
    }

    std::unique_lock room_lk(run_mutex_, std::try_to_lock);
    BattleContext* ctx = nullptr;
    std::string error;
    if (!room_lk) {
        error = "引擎未泊车：等输入提示后再注入";
    } else {
        std::lock_guard lk(mu_);
        if (!battle_started_ || !context_) {
            error = "battle not started";
        } else if (!waiting_ || abandoned_ || battle_finished_reported_) {
            error = "引擎未泊车：等输入提示后再注入";
        } else {
            stop_shadow_locked("debug_mutate");
            ctx = context_.get();
        }
    }
    if (!ctx) {
        if (room_lk) room_lk.unlock();
        reply(nlohmann::json{{"ok", false}, {"error", error}}.dump());
        return;
    }

    // —— 逐条执行，与房间推进和克隆互斥 ——
    nlohmann::json notes = nlohmann::json::array();
    {
        std::lock_guard<std::mutex> run_lk(ctx->run_mutex);
        for (const auto& item : doc["ops"]) {
            if (!item.is_object() || !item.contains("op")) {
                notes.push_back("✗ 非法操作项");
                continue;
            }
            const std::string op = item.value("op", "");
            const auto ival = [&item](const char* key, int dflt) {
                return item.contains(key) && item[key].is_number_integer()
                           ? item[key].get<int>() : dflt;
            };
            battle_mutate::Outcome out;
            if (op == "set_hp") {
                out = battle_mutate::set_hp(*ctx, ival("side", -1), ival("slot", -1),
                                            ival("value", 0));
            } else if (op == "set_pp") {
                out = battle_mutate::set_pp(*ctx, ival("side", -1), ival("slot", -1),
                                            ival("skill", -1), ival("value", 0));
            } else if (op == "set_level") {
                out = battle_mutate::set_level(*ctx, ival("side", -1), ival("stat", -1),
                                               ival("value", 0));
            } else if (op == "anomaly") {
                out = battle_mutate::apply_anomaly(*ctx, ival("side", -1), ival("id", -1),
                                                   ival("rounds", 1));
            } else if (op == "cure") {
                out = battle_mutate::cure_anomaly(*ctx, ival("side", -1), ival("id", -1));
            } else if (op == "mark") {
                out = battle_mutate::attach_mark(*ctx, ival("src", -1), ival("dst", -1));
            } else if (op == "unmark") {
                out = battle_mutate::clear_marks(*ctx, ival("side", -1));
            } else {
                out = battle_mutate::Outcome{false, "", "unknown op: " + op};
            }
            if (out.ok) {
                notes.push_back(out.note);
                log_room("INFO", match_id_, "手术: " + out.note);
            } else {
                notes.push_back("✗ " + out.err);
                log_room("WARN", match_id_, "手术被拒: " + out.err);
            }
        }
    }

    room_lk.unlock();
    nlohmann::json body;
    body["ok"] = true;
    body["notes"] = notes;
    reply(body.dump());
    // 状态变了：把新快照推给客户端（mutation 结果立刻可见）。
    send_frame_to_all_seats(proto::build_frame(
        proto::Command::SYNC_STATE, static_cast<std::uint32_t>(match_id_), state_json()));
}

bool Room::is_waiting_for_input() const {
    std::lock_guard<std::mutex> lk(mu_);
    return waiting_;
}

int Room::waiting_player() const {
    std::lock_guard<std::mutex> lk(mu_);
    return waiting_player_;
}

std::string Room::state_json() {
    std::lock_guard run_lk(run_mutex_);
    std::lock_guard lk(mu_);
    if (context_ == nullptr) {
        return std::string("{\"error\":\"battle not started\"}");
    }
    return context_->getStateJson();
}

std::string Room::legal_actions_json(int player) {
    std::lock_guard run_lk(run_mutex_);
    std::lock_guard lk(mu_);
    if (context_ == nullptr) {
        return std::string("{\"error\":\"battle not started\"}");
    }
    if (player < 0) {
        player = waiting_ ? waiting_player_ : 0;
    }
    return legal_actions_to_json(compute_legal_actions(*context_, player));
}

std::string Room::full_state_json() {
    std::lock_guard run_lk(run_mutex_);
    std::lock_guard lk(mu_);
    if (context_ == nullptr) {
        return std::string("{\"error\":\"battle not started\"}");
    }
    return context_->getFullStateJson();
}

}  // namespace server
