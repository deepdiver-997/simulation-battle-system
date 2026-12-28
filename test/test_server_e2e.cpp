// 服务端端到端测试：真的起一个 server（reactor + BattleService），真的用 socket 打一局。
//
// 为什么需要它（而不是只测各层）：手工联调一次性暴露过两个只有端到端才会现形的问题 ——
//   1. 线格式大端被直接当本机序交给 FSM（m_buffer 是 memcpy 成 int[] 读的），
//      小端机上 action_type=1 变成 16777216 → 所有动作被判"rejected"；
//   2. 房间被回收后，队列里还排着持有裸 BattleContext* 的推进任务 → 锁已销毁的互斥量。
// 两者都是"各层单测全绿、合起来不能用"。所以这里断言的是**可观测的业务结果**：
// 发一个技能之后，事件带里必须出现体力变化（动作真生效了），而不是"服务端没报错"。
//
// 依赖：必须在仓库根运行（与场景测试同）—— 相对路径加载
// scripts/data/processed/seer_unity.sqlite 与 resources/<lib>/liblib_1.dylib。
// Room 影子测试依赖当前构建部署的插件（moves_plugin_deploy 等）来加载已审计词条。

#include <net/framing.h>
#include <server/legal_actions.h>
#include <server/protocol.h>

#include "scenario/scenario_harness.h"

#include <entities/numerical-properties.h>
#include <entities/pet_factory.h>
#include <fsm/state.h>
#include <net/reactor.h>
#include <server/room.h>
#include <server/service.h>
#include <server/session.h>
#include <thread_pool/thread_pool_base.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int g_failed = 0;

void check(bool cond, const std::string& what) {
    std::printf("  [%s] %s\n", cond ? "ok  " : "FAIL", what.c_str());
    if (!cond) {
        ++g_failed;
    }
}

// ------------------------------------------------------------ 测试客户端

struct Frame {
    proto::Command command;
    std::string payload;
};

class TestClient {
public:
    ~TestClient() { close_socket(); }

    bool connect_to(std::uint16_t port) {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd_ < 0) {
            return false;
        }
        int one = 1;
        ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = inet_addr("127.0.0.1");
        return ::connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    }

    bool send(proto::Command cmd, std::uint32_t uuid, const std::string& payload) {
        const std::string frame = proto::build_frame(cmd, uuid, payload);
        std::size_t off = 0;
        while (off < frame.size()) {
            const ssize_t n = ::send(fd_, frame.data() + off, frame.size() - off, 0);
            if (n > 0) {
                off += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return false;
        }
        return true;
    }

    // 读到 pred 成立为止（或超时）。返回 pred 最终是否成立。
    template <class Pred>
    bool pump_until(Pred pred, int timeout_ms) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        if (pred()) {
            return true;
        }
        char buf[64 * 1024];
        while (std::chrono::steady_clock::now() < deadline) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(fd_, &rfds);
            timeval tv;
            tv.tv_sec = 0;
            tv.tv_usec = 50 * 1000;
            const int ready = ::select(fd_ + 1, &rfds, nullptr, nullptr, &tv);
            if (ready > 0) {
                const ssize_t n = ::recv(fd_, buf, sizeof(buf), 0);
                if (n > 0) {
                    const bool ok = framer_.feed(buf, static_cast<std::size_t>(n),
                                                [this](const char* f, std::size_t l) {
                                                    proto::Header h;
                                                    if (proto::parse_header(f, l, h)) {
                                                        frames_.push_back(Frame{
                                                            h.command,
                                                            std::string(f + proto::kHeaderSize,
                                                                        l - proto::kHeaderSize)});
                                                    }
                                                });
                    if (!ok) {
                        bad_frame_ = true;
                        return false;
                    }
                } else if (n == 0) {
                    closed_ = true;
                    return pred();
                }
            }
            if (pred()) {
                return true;
            }
        }
        return pred();
    }

    // 取最后一条某类型消息的载荷。
    const std::string* last_payload(proto::Command cmd) const {
        for (auto it = frames_.rbegin(); it != frames_.rend(); ++it) {
            if (it->command == cmd) {
                return &it->payload;
            }
        }
        return nullptr;
    }

    int count(proto::Command cmd) const {
        int n = 0;
        for (const auto& f : frames_) {
            if (f.command == cmd) {
                ++n;
            }
        }
        return n;
    }

    bool bad_frame() const { return bad_frame_; }
    bool closed() const { return closed_; }
    const std::vector<Frame>& frames() const { return frames_; }

    // 关闭连接（触发服务端 close 回调）。TestClient 持有 fd 且不可拷贝，
    // 所以"断开"必须显式调用，不能靠赋值一个空对象。
    void disconnect() { close_socket(); }

    // 按到达顺序取下一条"需要客户端反应"的消息，跳过其它类型。
    //
    // 必须用游标按序消费，不能"每次取最后一条 INPUT_REQUIRED"：最后一条是**旧**的，
    // 会让自动对打反复基于同一条过期提示重复提交动作 —— 实测症状是打不完（回合数堆到
    // 几十却毫无进展），而它看起来像服务端的问题，其实是测试自己的错。
    // 只查询"游标之后有没有待反应的新消息"，不消费。给 pump_until 的谓词用。
    bool has_pending_trigger(std::size_t cursor) const {
        for (std::size_t i = cursor; i < frames_.size(); ++i) {
            if (frames_[i].command == proto::Command::INPUT_REQUIRED ||
                frames_[i].command == proto::Command::BATTLE_OVER) {
                return true;
            }
        }
        return false;
    }

    bool take_next_trigger(std::size_t& cursor, proto::Command& cmd, std::string& payload) {
        while (cursor < frames_.size()) {
            const Frame& f = frames_[cursor];
            ++cursor;
            if (f.command == proto::Command::INPUT_REQUIRED ||
                f.command == proto::Command::BATTLE_OVER) {
                cmd = f.command;
                payload = f.payload;
                return true;
            }
        }
        return false;
    }

private:
    void close_socket() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    int fd_ = -1;
    net::LengthPrefixedFramer framer_{1u << 20, proto::kHeaderSize};
    std::vector<Frame> frames_;
    bool bad_frame_ = false;
    bool closed_ = false;
};

// 文档里的 init012 预设阵容（双方都是 12 号精灵、不同技能组）。
std::string init012_lineup() {
    return "{\"side1\":{\"petId\":12,\"skills\":[10038,10057,10001,10008,10009]},"
           "\"side2\":{\"petId\":12,\"skills\":[10001,10008,10009,10033,20017]}}";
}

// 从 INPUT_REQUIRED 载荷里挑一个合法动作并提交。返回 false = 没得可选。
bool auto_play_one(TestClient& c, const std::string& input_required_payload) {
    nlohmann::json doc;
    try {
        doc = nlohmann::json::parse(input_required_payload);
    } catch (const std::exception&) {
        return false;
    }
    const int player = doc.value("player", -1);
    if (player < 0 || !doc.contains("legal")) {
        return false;
    }
    const auto& legal = doc["legal"];

    if (legal.value("mustChoosePet", false)) {
        for (const auto& p : legal["pets"]) {
            if (p.value("usable", false) && !p.value("onStage", false)) {
                return c.send(proto::Command::CHOOSE_PET, 1,
                              proto::build_action_payload(
                                  player, static_cast<int>(proto::ActionType::CHOOSE_PET),
                                  p.value("slot", 0)));
            }
        }
        return false;
    }
    for (const auto& sk : legal["skills"]) {
        if (sk.value("usable", false)) {
            return c.send(proto::Command::SELECT_SKILL, 1,
                          proto::build_action_payload(
                              player, static_cast<int>(proto::ActionType::SELECT_SKILL),
                              sk.value("index", 0)));
        }
    }
    return false;
}

// 事件带里双方的总体力（用来判断"有没有真的发生变化"）。
bool tape_hp(const std::string& tape_payload, int& hp0, int& hp1) {
    nlohmann::json doc;
    try {
        doc = nlohmann::json::parse(tape_payload);
    } catch (const std::exception&) {
        return false;
    }
    if (!doc.contains("samples") || doc["samples"].empty()) {
        return false;
    }
    const auto& last = doc["samples"].back();
    hp0 = last["hp"][0].get<int>();
    hp1 = last["hp"][1].get<int>();
    return true;
}

// Drive real Room jobs one at a time; the socket tests below cover delivery.
class ManualPool final : public ThreadPoolBase {
public:
    void start() override { running_ = true; }
    void stop(bool wait_for_tasks) override {
        if (wait_for_tasks) {
            while (run_one()) {}
        }
        jobs_.clear();
        running_ = false;
    }
    std::size_t thread_count() const override { return 0; }
    bool is_running() const override { return running_; }
    std::size_t queued() const { return jobs_.size(); }

    bool run_one() {
        if (jobs_.empty()) {
            return false;
        }
        auto job = std::move(jobs_.front());
        jobs_.pop_front();
        job();
        return true;
    }

protected:
    void post_impl(std::function<void()> job) override { jobs_.push_back(std::move(job)); }

private:
    bool running_ = false;
    std::deque<std::function<void()>> jobs_;
};

using ShadowState = server::Room::ShadowState;
using Action = proto::ActionType;

BattleCreateRequest room_shadow_lineup() {
    BattleCreateRequest lineup;
    for (auto* party : {&lineup.side1, &lineup.side2}) {
        for (auto& pet : *party) {
            pet.pet_id = -1;
        }
    }
    // Same naturally learned bars as the registered clone fixture. No stat or effect overrides.
    lineup.side1[0].pet_id = 6;
    lineup.side1[0].chosen_skills_id = {20010, 10004, 10018, 10024, 10027};
    lineup.side2[0].pet_id = 12;
    lineup.side2[0].chosen_skills_id = {10037, 10001, 10008, 10009, 10033};
    lineup.side2[1].pet_id = 120;
    lineup.side2[1].chosen_skills_id = {10001, 10088, 10297, 10354, 10355};
    return lineup;
}

struct ShadowRoomFixture {
    explicit ShadowRoomFixture(server::BattleService& service) {
        pool->start();
        auto session = std::make_shared<server::Session>(1, net::ConnectionPtr{}, service);
        check(room->attach_seat(0, session), "null-connection session occupies the solo seat");
        session->bind_room(room, 0);
    }
    // A queued Room job holds a strong reference to the Room, which owns the pool.
    ~ShadowRoomFixture() { pool->stop(false); }

    bool provision(const BattleCreateRequest& lineup) {
        std::string error;
        const bool submitted = room->submit_lineup(lineup, error);
        const bool ok = submitted && error.empty() && room->battle_started() && pool->queued() == 1;
        check(ok, "factory lineup provisions Room and queues the initial run: " + error);
        return ok;
    }

    bool waiting_for(int player) const {
        return room->is_waiting_for_input() && room->waiting_player() == player;
    }

    void submit(int player, Action action, int index) {
        room->submit_action(0, player, static_cast<int>(action), index);
    }

    bool attach_shadow() {
        const auto before = room->full_state_json();
        std::string error;
        const bool started = room->start_shadow(error);
        const auto report = room->shadow_report();
        const bool ok = started && report.state == ShadowState::Active && report.compared == 0 &&
                        report.snapshot == before && room->full_state_json() == before;
        check(ok, "shadow attaches at the parked decision without changing primary: " + error);
        return ok;
    }

    void expect_attach_refused(const std::string& when, const std::string& error_detail = {}) {
        const auto before = room->full_state_json();
        const auto previous = room->shadow_report();
        const auto queued = pool->queued();
        const int player = room->waiting_player();
        const bool waiting = room->is_waiting_for_input();
        std::string error;
        const bool started = room->start_shadow(error);
        const auto report = room->shadow_report();
        check(!started && !error.empty() && error.find(error_detail) != std::string::npos &&
                  report.state == ShadowState::Off && report.compared == previous.compared &&
                  report.reason == previous.reason && report.snapshot == previous.snapshot &&
                  room->full_state_json() == before && pool->queued() == queued &&
                  room->waiting_player() == player && room->is_waiting_for_input() == waiting,
              "shadow attach refuses " + when + " without mutation: " + error);
    }

    std::shared_ptr<ManualPool> pool = std::make_shared<ManualPool>();
    server::RoomPtr room = std::make_shared<server::Room>(1234, pool, 1);
};

void test_room_shadow_replay(server::BattleService& service) {
    std::printf("\n== Room shadow: packet replay, retry, active switch and normal finish ==\n");
    ShadowRoomFixture fixture(service);
    fixture.expect_attach_refused("before provisioning");
    if (!fixture.provision(room_shadow_lineup())) {
        return;
    }
    fixture.expect_attach_refused("with the initial run still queued");
    if (!fixture.pool->run_one() || !fixture.waiting_for(0)) {
        check(false, "primary opens at player 0's decision");
        return;
    }

    auto& room = *fixture.room;
    const int initial_pp = nlohmann::json::parse(room.full_state_json())
                               ["player0"]["party"][0]["skills"][0]["pp"].get<int>();
    fixture.submit(0, Action::SELECT_SKILL, 0);  // Collected before shadow attaches; not yet cast.
    check(fixture.pool->queued() == 1 && !room.is_waiting_for_input(),
          "player 0's input is dispatched but its run has not executed");
    fixture.expect_attach_refused("with a dispatched input awaiting its run");
    if (!fixture.pool->run_one() || !fixture.waiting_for(1)) {
        check(false, "first actor is collected and the second actor is now waiting");
        return;
    }
    const auto parked = nlohmann::json::parse(room.full_state_json());
    const auto& first_choice = parked["workspace"]["roundChoice"][0]["player0"];
    check(first_choice["type"] == static_cast<int>(Action::SELECT_SKILL) && first_choice["index"] == 0 &&
              parked["player0"]["party"][0]["skills"][0]["pp"] == initial_pp,
          "attach boundary contains player 0's collected but uncast skill");
    if (!fixture.attach_shadow()) {
        return;
    }

    std::uint64_t compared = 0;
    const auto verify_comparison = [&](const std::string& step) {
        const auto report = room.shadow_report();
        const bool finished = room.current_state() == static_cast<int>(State::FINISHED);
        const bool ok = report.state == (finished ? ShadowState::Completed : ShadowState::Active) &&
                        report.compared == ++compared && report.snapshot == room.full_state_json();
        check(ok, "compared exactly one consumed packet: " + step + " (" + report.reason + ")");
        return ok;
    };
    const auto before_rejection = room.full_state_json();
    fixture.submit(1, Action::CHOOSE_PET, 5);  // In range for Room, but the FSM rejects the empty slot.
    if (!fixture.pool->run_one() || fixture.pool->queued() != 0 || !fixture.waiting_for(1)) {
        check(false, "FSM rejects empty slot and parks without posting another run");
        return;
    }
    if (!verify_comparison("rejected empty-slot selection")) {
        return;
    }
    const auto rejected = room.shadow_report();
    check(room.full_state_json() == before_rejection && rejected.state == ShadowState::Active &&
              rejected.compared == compared && rejected.snapshot == before_rejection,
          "a rejected packet preserves the parked decision");

    const auto play = [&](int player, Action action, int index, const std::string& step) {
        if (!fixture.waiting_for(player)) {
            check(false, "expected actor for " + step);
            return false;
        }
        fixture.submit(player, action, index);
        if (!fixture.pool->run_one() || fixture.pool->queued() != 0) {
            check(false, "expected one run without a rejection retry for " + step);
            return false;
        }
        return verify_comparison(step);
    };
    if (!play(1, Action::SELECT_SKILL, 1, "first round, resolving player 0's Sword Dance")) {
        return;
    }
    const auto check_cast = [&](int casts) {
        const auto battle = nlohmann::json::parse(room.full_state_json());
        const auto& caster = battle["player0"]["party"][0];
        constexpr int attack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
        check(caster["skills"][0]["pp"] == initial_pp - casts && caster["levels"][attack] == 2 * casts,
              "factory-built Sword Dance actually spends PP and raises Attack");
    };
    check_cast(1);
    if (!play(0, Action::NONE, 0, "skip before foe's active switch") ||
        !play(1, Action::CHOOSE_PET, 1, "active switch to the reserve")) {
        return;
    }
    const auto switched = nlohmann::json::parse(room.full_state_json());
    check(switched["player1"]["onStage"] == 1 && switched["player1"]["party"][0]["alive"] == true &&
              switched["player1"]["party"][1]["id"] == 120,
          "living foe actually switches to pet 120");
    if (!play(0, Action::SELECT_SKILL, 0, "select Sword Dance with shadow attached") ||
        !play(1, Action::SELECT_SKILL, 0, "resolve the second cast")) {
        return;
    }
    check_cast(2);

    for (int packet = 0; packet < 24 && room.current_state() != static_cast<int>(State::FINISHED); ++packet) {
        const int player = room.waiting_player();
        if (room.current_state() == static_cast<int>(State::CHOOSE_AFTER_DEATH)) {
            if (!play(1, Action::CHOOSE_PET, 0, "replace the defeated reserve")) {
                return;
            }
        } else {
            const auto battle = nlohmann::json::parse(room.full_state_json());
            const int index = player == 0 ? 1 : (battle["player1"]["onStage"] == 1 ? 2 : 0);
            if (player < 0 || player > 1) {
                check(false, "primary parked without a valid actor before knockout");
                return;
            }
            if (!play(player, Action::SELECT_SKILL, index, "attack toward knockout")) {
                return;
            }
        }
    }
    const auto final = room.shadow_report();
    const auto battle = nlohmann::json::parse(room.full_state_json());
    check(final.state == ShadowState::Completed && final.reason == "normal" &&
              final.compared == compared && compared > 6 && final.snapshot == room.full_state_json() &&
              room.current_state() == static_cast<int>(State::FINISHED) &&
              ((battle["player0"]["aliveCount"] == 0) != (battle["player1"]["aliveCount"] == 0)),
          "shadow reports normal knockout with its final comparison and the primary's final snapshot");
}

void test_room_shadow_cancellation(server::BattleService& service) {
    std::printf("\n== Room shadow: last seat and queued-packet cancellation ==\n");
    {
        ShadowRoomFixture fixture(service);
        if (!fixture.provision(room_shadow_lineup()) || !fixture.pool->run_one() || !fixture.attach_shadow()) {
            return;
        }
        auto& room = *fixture.room;
        room.detach_seat(0);
        const auto retired = room.shadow_report();
        check(!room.has_any_seat() && fixture.pool->queued() == 0 &&
                  retired.state == ShadowState::Cancelled && retired.reason == "last_seat_disconnected" &&
                  retired.compared == 0,
              "idle last-seat detach retires the shadow synchronously, without another run");
        const bool cancelled_again = room.cancel_shadow();
        const auto after = room.shadow_report();
        check(!cancelled_again && after.state == retired.state && after.reason == retired.reason &&
                  after.compared == retired.compared && after.snapshot == retired.snapshot,
              "repeat cancel cannot overwrite the disconnect report");
    }
    {
        ShadowRoomFixture fixture(service);
        if (!fixture.provision(room_shadow_lineup()) || !fixture.pool->run_one()) {
            return;
        }
        auto& room = *fixture.room;
        // 2026-12-21 输入顺序线：还没轮到提示的一方提前交，包按到达顺序**立即**被受理。
        // （此前它被按人私下排队，要等到"轮到自己"才派发——于是 0 号永远先被解析。）
        fixture.submit(1, Action::SELECT_SKILL, 1);
        check(fixture.pool->queued() == 1 && !room.is_waiting_for_input(),
              "early packet from the non-acting player is dispatched on arrival");
        if (!fixture.pool->run_one() || !fixture.waiting_for(0) || fixture.pool->queued() != 0) {
            check(false, "player 1 is collected first; the primary then waits for player 0");
            return;
        }
        fixture.submit(0, Action::NONE, 0);
        if (!fixture.pool->run_one() || !fixture.waiting_for(0) || fixture.pool->queued() != 0) {
            check(false, "both primary packets resolve before attaching at the next clean decision");
            return;
        }
        if (!fixture.attach_shadow()) {
            return;
        }
        fixture.submit(0, Action::SELECT_SKILL, 0);
        check(fixture.pool->queued() == 1, "primary packet waits in the manual pool before cancellation");
        check(room.cancel_shadow(), "manual cancellation accepts a queued primary packet");
        check(fixture.pool->run_one() && fixture.waiting_for(1) && fixture.pool->queued() == 0,
              "queued packet still advances the primary after shadow cancellation");
        const auto report = room.shadow_report();
        check(report.state == ShadowState::Cancelled && report.reason == "manual" && report.compared == 0,
              "cancelled shadow does not replay the queued packet");
    }
}

void test_room_shadow_unverified_effect(server::BattleService& service) {
    std::printf("\n== Room shadow: unaudited factory skill refuses attachment ==\n");
    ShadowRoomFixture fixture(service);
    auto lineup = room_shadow_lineup();
    // Pet 8 naturally learns Spark, whose native effect 12 is not clone-audited.
    lineup.side1[0].pet_id = 8;
    lineup.side1[0].chosen_skills_id = {10007, 10006, 10028, 10031, 20013};
    if (!fixture.provision(lineup) || !fixture.pool->run_one()) {
        return;
    }
    check(fixture.waiting_for(0), "unaudited lineup starts and parks normally");
    fixture.expect_attach_refused("for the unaudited Spark move", "skill 10007");
    fixture.submit(0, Action::NONE, 0);
    check(fixture.pool->run_one() && fixture.waiting_for(1) &&
              fixture.room->shadow_report().state == ShadowState::Off,
          "primary proceeds normally without a shadow after refused attachment");
}

// 输入顺序（2026-12-21 用户定稿）：Room 把包按到达顺序写进 ctx 的输入缓冲区，FSM 逐包
// 解析——不再"轮到谁才派发谁"。"先提交"以**提交成功**为准：先交的坏包不算。
// 登场先后本身由 scenario_116 在内核层钉死；这里钉的是服务端确实按到达顺序送包。
void test_room_arrival_order(server::BattleService& service) {
    std::printf("\n== Room input: arrival order of successful submissions ==\n");
    ShadowRoomFixture fixture(service);
    if (!fixture.provision(room_shadow_lineup())) {
        return;
    }
    if (!fixture.pool->run_one() || !fixture.waiting_for(0)) {
        check(false, "primary opens at player 0's decision");
        return;
    }
    auto& room = *fixture.room;
    const auto state = [&] { return nlohmann::json::parse(room.full_state_json()); };
    const auto at_window = [&](int round) {
        return fixture.waiting_for(0) && fixture.pool->queued() == 0 && state().value("round", -1) == round;
    };

    // R1 正常打完，停在第 2 回合的选择窗口（首回合双方中切强制房主先，不拿它验顺序）。
    fixture.submit(0, Action::SELECT_SKILL, 0);
    if (!fixture.pool->run_one() || !fixture.waiting_for(1) || fixture.pool->queued() != 0) {
        check(false, "round 1: player 0 collected, waiting for player 1");
        return;
    }
    fixture.submit(1, Action::SELECT_SKILL, 1);
    if (!fixture.pool->run_one() || !at_window(1)) {
        check(false, "round 1 resolved; parked at round 2's decision");
        return;
    }

    // 用户的例子 ①：0 号先交一个**引擎级**非法动作（切空位 5——下标在范围内，过得了 Room
    // 的校验，只有 FSM 的合法性判定拦得住）。
    fixture.submit(0, Action::CHOOSE_PET, 5);
    if (!fixture.pool->run_one() || !at_window(1)) {
        check(false, "FSM rejects player 0's empty-slot switch and still waits for player 0");
        return;
    }

    // ②：1 号此刻还没被提示（提示只发给 0 号），提前交合法动作——立即受理。
    fixture.submit(1, Action::CHOOSE_PET, 1);
    check(fixture.pool->queued() == 1 && !room.is_waiting_for_input(),
          "player 1's valid packet is dispatched on arrival although the prompt addresses player 0");
    if (!fixture.pool->run_one() || !fixture.waiting_for(0) || fixture.pool->queued() != 0) {
        check(false, "player 1 is collected; the primary waits for player 0");
        return;
    }
    {
        const auto s = state();
        check(s.value("firstSubmittedSide", -99) == 1,
              "first successful submitter is player 1: player 0's earlier packet was illegal");
        check(s["player1"]["onStage"] == 1 && s["player0"]["onStage"] == 0,
              "player 1 has already switched in; player 0 has not moved");
        check(s["operationCollected"]["player0"] == false &&
                  s["operationCollected"]["player1"] == true,
              "only player 1's action is collected");
    }

    // ③：0 号重交成功 → 交齐，本回合打完。
    fixture.submit(0, Action::NONE, 0);
    if (!fixture.pool->run_one() || !at_window(2)) {
        check(false, "round 2 resolved; parked at round 3's decision");
        return;
    }
    check(state().value("firstSubmittedSide", -99) == -1, "the marker resets with the new window");

    // 同一方连交两次：三个包排一次推进，按到达顺序解析；0 号的第二包被 FSM 拒并消费。
    {
        if (!fixture.attach_shadow()) return;
        const auto before = state();
        const int pp0 = before["player0"]["party"][0]["skills"][0]["pp"].get<int>();
        const int pp1 = before["player0"]["party"][0]["skills"][1]["pp"].get<int>();
        fixture.submit(0, Action::SELECT_SKILL, 0);
        fixture.submit(0, Action::SELECT_SKILL, 1);  // 同一方第二包
        fixture.submit(1, Action::SELECT_SKILL, 0);
        check(fixture.pool->queued() == 1, "three queued packets need exactly one posted run");
        if (!fixture.pool->run_one() || !at_window(3)) {
            check(false, "the run drains all three packets and parks at round 4 without a retry run");
            return;
        }
        const auto report = room.shadow_report();
        const auto after = state();
        const auto replayed = nlohmann::json::parse(report.snapshot);
        const auto delta = nlohmann::json::diff(after, replayed);
        check(report.state == ShadowState::Active && report.compared == 3 && delta.empty(),
              "shadow replays the entire FIFO batch, including the rejection: " + report.reason +
                  (delta.empty() ? "" : " " + delta.dump()));
        const auto& skills = after["player0"]["party"][0]["skills"];
        check(skills[0]["pp"] == pp0 - 1 && skills[1]["pp"] == pp1,
              "player 0's first choice is the one that was cast; the duplicate cast nothing");
        check(after["bufferInfo"]["bufferSize"] == 0 && after["bufferInfo"]["isEmpty"] == true,
              "the rejected packet was consumed instead of drifting to this window");
    }

    // "客户端把双方动作一次发完"（solo 主力用法）：两包排一次推进，顺序 = 发送顺序。
    // 双方都空过：不改变场面，这一段只验"两包一次推进"。
    fixture.submit(0, Action::NONE, 0);
    fixture.submit(1, Action::NONE, 0);
    check(fixture.pool->queued() == 1, "both actions sent back-to-back share one posted run");
    if (!fixture.pool->run_one() || fixture.pool->queued() != 0) {
        check(false, "one run consumes both packets without a rejection retry");
        return;
    }
    check(at_window(4), "round 4 resolved; parked at round 5's decision");
}

void test_active_switch_legal_actions() {
    std::printf("\n== Active switch restrictions: legal menu and FSM agree ==\n");
    using FsmAction = BattleFsm::ActionType;
    const auto victim = scenario::make_pet(1, "switch target", {10037, 10037, 10037, 10037, 10037},
                                           /*speed=*/100, /*atk=*/10, /*hp=*/100);
    const auto party = scenario::make_party(victim);
    const auto check_lock = [](scenario::ScenarioBattle& battle, int side, const std::string& label) {
        auto& ctx = battle.ctx();
        const auto menu = server::compute_legal_actions(ctx, side);
        check(!menu.pets[0].usable && !menu.pets[1].usable &&
                  menu.pets[1].reason == "active_switch_blocked" && menu.can_skip && !menu.expel_locked,
              label + ": menu blocks both same-slot and reserve switches, but not skip");
        battle.submit_operation(side, FsmAction::CHOOSE_PET, 1);
        check(ctx.on_stage[side] == 0 && !ctx.operation_collected[side],
              label + ": FSM rejects a raw switch without consuming the action window");
    };

    for (const auto id : {AbnormalStatusId::Stasis, AbnormalStatusId::Crippled}) {
        scenario::ScenarioBattle battle(party, party);
        battle.start();
        auto& ctx = battle.ctx();
        check(server::compute_legal_actions(ctx, 0).pets[1].usable, "normal reserve is selectable");
        ctx.apply_abnormal_status_for_rounds(0, static_cast<int>(id), 1);
        check_lock(battle, 0, abnormal_status_name_cn(static_cast<int>(id)));
        battle.submit_operation(0, FsmAction::NONE, 0);
        battle.submit_operation(1, FsmAction::NONE, 0);
        check(server::compute_legal_actions(ctx, 0).pets[1].usable, "expiry restores the reserve option");
        battle.submit_operation(0, FsmAction::CHOOSE_PET, 1);
        check(ctx.on_stage[0] == 1, "FSM accepts the newly selectable reserve");
    }

    {
        scenario::ScenarioBattle battle(party, party);
        battle.start();
        auto& ctx = battle.ctx();
        ctx.rule_center_.grant_switch_lock(0, 9999, 1, 2, ctx.roundCount);
        const auto preview = server::compute_legal_actions(ctx, 1);
        check(preview.prospective && !preview.pets[1].usable &&
                  preview.pets[1].reason == "active_switch_blocked",
              "the other side's prospective menu honors an active switch-lock ticket");
        battle.submit_operation(0, FsmAction::NONE, 0);
        check_lock(battle, 1, "switch-lock ticket");
        for (auto& pet : ctx.seerRobot[1].elfPets) pet.is_locked = true;
        for (auto& skill : ctx.getPet(1).skills) skill.pp = 0;
        check(!server::has_any_legal_action(server::compute_legal_actions(ctx, 1)),
              "skip alone does not mask the legacy fallback when no pet was otherwise eligible");
    }

    {
        const auto killer = scenario::make_pet(2, "knockout attacker", {10037, 10037, 10037, 10037, 10037},
                                               /*speed=*/300, /*atk=*/5000, /*hp=*/100000);
        scenario::ScenarioBattle battle(party, scenario::make_party(killer));
        battle.start();
        battle.submit_operation(0, FsmAction::NONE, 0);
        battle.submit_operation(1, FsmAction::SELECT_SKILL, 0);
        auto& ctx = battle.ctx();
        ctx.rule_center_.grant_switch_lock(1, 9999, 0, 2, ctx.roundCount);
        const auto menu = server::compute_legal_actions(ctx, 0);
        check(menu.must_choose_pet && !menu.can_skip && menu.pets[1].usable &&
                  ctx.rule_center_.is_switch_locked(0, ctx.roundCount),
              "a living reserve stays selectable for mandatory replacement under a live ticket");
        battle.submit_operation(0, FsmAction::CHOOSE_PET, 1);
        check(ctx.on_stage[0] == 1 && !ctx.finish_flag, "FSM performs the mandatory replacement");
    }
}

void test_room_switch_lock_skip(server::BattleService& service) {
    std::printf("\n== Room input: a temporary switch lock can leave only skip ==\n");
    ShadowRoomFixture fixture(service);
    if (!fixture.provision(room_shadow_lineup())) return;
    if (!fixture.pool->run_one() || !fixture.waiting_for(0)) {
        check(false, "primary opens at player 0's decision");
        return;
    }
    auto& room = *fixture.room;
    auto ops = nlohmann::json::array();
    for (int i = 0; i < 5; ++i) {
        ops.push_back({{"op", "set_pp"}, {"side", 1}, {"slot", 0}, {"skill", i}, {"value", 0}});
    }
    ops.push_back({{"op", "anomaly"}, {"side", 1}, {"id", static_cast<int>(AbnormalStatusId::Stasis)}, {"rounds", 1}});
    room.debug_mutate(nlohmann::json{{"ops", ops}}.dump());

    fixture.submit(0, Action::NONE, 0);
    if (!fixture.pool->run_one() || !fixture.waiting_for(1)) {
        check(false, "Room waits for the locked side's skip instead of finishing as a dead end");
        return;
    }
    const auto menu = nlohmann::json::parse(room.legal_actions_json(1));
    const auto none_usable = [](const auto& items) {
        return std::none_of(items.begin(), items.end(), [](const auto& item) { return item.at("usable") == true; });
    };
    check(menu.at("canSkip") == true && none_usable(menu.at("skills")) &&
              none_usable(menu.at("pets")) && none_usable(menu.at("medicines")),
          "Room keeps the skip-only window alive without advertising a rejected switch");

    fixture.submit(1, Action::CHOOSE_PET, 1);
    check(fixture.pool->run_one() && fixture.waiting_for(1), "Room still waits after a raw locked switch");
    fixture.submit(1, Action::NONE, 0);
    if (!fixture.pool->run_one() || !fixture.waiting_for(0)) {
        check(false, "skip resolves the round and restores the next input window");
        return;
    }
    const auto after = nlohmann::json::parse(room.legal_actions_json(1));
    check(after.at("pets").at(1).at("usable") == true, "the expired lock no longer disables the reserve");
    fixture.submit(1, Action::CHOOSE_PET, 1);
    check(fixture.pool->run_one() && fixture.waiting_for(0) &&
              nlohmann::json::parse(room.full_state_json())["player1"]["onStage"] == 1,
          "Room accepts the reserve switch once the restriction expires");
}

}  // namespace

int main() {
    ::signal(SIGPIPE, SIG_IGN);

    if (!PetFactory::initialize_runtime_data()) {
        std::printf("初始化运行期数据失败（要在仓库根运行）\n");
        return 1;
    }

    server::BattleService::Options sopts;
    sopts.host = "127.0.0.1";
    sopts.port = 0;  // 由内核分配，避免与手工起的实例撞端口
    sopts.seat_count = 1;   // solo
    sopts.battle_threads = 2;
    // 多 worker：事件循环舰队 + 连接轮询分发 + adopt 移交路径全部在真实流量下被走到。
    // 两个连接大概率落在不同 worker 上，pvp 语义的跨 reactor 写路径也因此被覆盖。
    sopts.worker_count = 2;
    sopts.acceptor_count = 1;  // 单监听 + 轮询分发（port=0 时也只能是 1）

    server::BattleService service(sopts);
    test_room_shadow_replay(service);
    test_room_shadow_cancellation(service);
    test_room_shadow_unverified_effect(service);
    test_room_arrival_order(service);
    test_active_switch_legal_actions();
    test_room_switch_lock_skip(service);

    if (!service.start()) {
        std::printf("服务端启动失败\n");
        return 1;
    }
    const std::uint16_t port = service.local_port();
    std::printf("\n服务端已起，端口 %u（solo，2 workers）\n", static_cast<unsigned>(port));

    // 事件循环线程由 service 自己管理 —— 测试直接当客户端用。

    // ---------------------------------------------------------- 开局与事件带
    std::printf("\n== 开局：房间信息 + 事件带 + 待输入 ==\n");
    TestClient c;
    {
        check(c.connect_to(port), "客户端连接成功");
        check(c.send(proto::Command::INIT_BATTLE_JSON, 1, init012_lineup()), "发送 JSON 阵容");

        check(c.pump_until([&] { return c.last_payload(proto::Command::INPUT_REQUIRED) != nullptr; },
                           5000),
              "收到 INPUT_REQUIRED（开局推进到选择期）");
        check(!c.bad_frame(), "全程没有非法帧（成帧器未拒绝过数据）");

        const std::string* room = c.last_payload(proto::Command::ROOM_INFO);
        check(room != nullptr, "收到 ROOM_INFO");
        if (room != nullptr) {
            const auto doc = nlohmann::json::parse(*room);
            check(doc.value("seats", 0) == 1 && doc.value("mode", std::string()) == "solo",
                  "ROOM_INFO 标明 solo / 1 座位");
        }

        const std::string* tape = c.last_payload(proto::Command::TAPE);
        check(tape != nullptr, "收到 TAPE（开局推进的事件带）");
        if (tape != nullptr) {
            const auto doc = nlohmann::json::parse(*tape);
            check(doc.value("from", -1) == 1, "事件带序号从 1 开始");
            check(doc["samples"].size() >= 2, "开局事件带含多个时点（GAME_START 起）");
            const auto& first = doc["samples"].front();
            check(first.value("state", 999) == -1, "首个时点是 GAME_START(-1)");
        }

        const std::string* req = c.last_payload(proto::Command::INPUT_REQUIRED);
        if (req != nullptr) {
            const auto doc = nlohmann::json::parse(*req);
            check(doc.value("player", -1) == 0, "开局先等玩家 0 操作");
            check(doc.contains("snapshot"), "INPUT_REQUIRED 内嵌权威快照");
            int usable = 0;
            for (const auto& sk : doc["legal"]["skills"]) {
                if (sk.value("usable", false)) {
                    ++usable;
                }
            }
            check(usable > 0, "开局合法动作集里有可用技能");
        }
    }

    // -------------------------------------------------- 关键：动作真的生效了吗
    std::printf("\n== 提交技能后，事件带里必须出现体力变化 ==\n");
    int hp0_before = 0;
    int hp1_before = 0;
    {
        const std::string* tape = c.last_payload(proto::Command::TAPE);
        check(tape != nullptr && tape_hp(*tape, hp0_before, hp1_before), "取到开局末态体力");

        const std::size_t tape_count_before = static_cast<std::size_t>(c.count(proto::Command::TAPE));
        // robot=0 用技能 0。这条断言专门守字节序：若 m_buffer 的字节序写错，
        // 动作会被 FSM 判成非法，体力不会变。
        check(c.send(proto::Command::SELECT_SKILL, 1,
                     proto::build_action_payload(0, static_cast<int>(proto::ActionType::SELECT_SKILL), 0)),
              "提交玩家0 技能0");

        check(c.pump_until([&] { return c.count(proto::Command::TAPE) > static_cast<int>(tape_count_before); },
                           5000),
              "收到新的事件带");
        check(c.last_payload(proto::Command::CMD_ERROR) == nullptr, "动作没有被拒绝（无 ERROR）");

        // 等两个玩家都提交完（solo 下轮流提示），跑完一个回合。
        {
            std::size_t cursor = 0;
            proto::Command trig = proto::Command::INVALID;
            std::string payload;
            for (int i = 0; i < 6; ++i) {
                if (!c.pump_until([&] { return c.has_pending_trigger(cursor); }, 3000)) {
                    break;
                }
                if (!c.take_next_trigger(cursor, trig, payload)) {
                    break;
                }
                if (trig == proto::Command::BATTLE_OVER) {
                    break;
                }
                if (!auto_play_one(c, payload)) {
                    break;
                }
            }
        }

        int hp0_after = 0;
        int hp1_after = 0;
        const std::string* tape_after = c.last_payload(proto::Command::TAPE);
        check(tape_after != nullptr && tape_hp(*tape_after, hp0_after, hp1_after), "取到回合后体力");
        check(hp0_after != hp0_before || hp1_after != hp1_before,
              "体力确实变了（" + std::to_string(hp0_before) + "/" + std::to_string(hp1_before) +
                  " → " + std::to_string(hp0_after) + "/" + std::to_string(hp1_after) +
                  "）—— 证明动作真的进了 FSM");
    }

    // -------------------------------------------------------------- 非法输入
    std::printf("\n== 非法输入要被拒并给出原因 ==\n");
    {
        const int err_before = c.count(proto::Command::CMD_ERROR);
        // index 越界（技能只有 5 个）
        check(c.send(proto::Command::SELECT_SKILL, 1,
                     proto::build_action_payload(0, static_cast<int>(proto::ActionType::SELECT_SKILL), 99)),
              "发送越界技能下标");
        check(c.pump_until([&] { return c.count(proto::Command::CMD_ERROR) > err_before; }, 3000),
              "收到 ERROR");
        const std::string* err = c.last_payload(proto::Command::CMD_ERROR);
        check(err != nullptr && !err->empty(), "ERROR 带非空原因");
    }
    {
        // solo 下座位 0 能驱动双方，但如果声称操作玩家 2（不存在）必须被拒
        const int err_before = c.count(proto::Command::CMD_ERROR);
        check(c.send(proto::Command::SELECT_SKILL, 1,
                     proto::build_action_payload(7, static_cast<int>(proto::ActionType::SELECT_SKILL), 0)),
              "发送 robot=7（越界玩家）");
        check(c.pump_until([&] { return c.count(proto::Command::CMD_ERROR) > err_before; }, 3000),
              "越界玩家被拒");
    }

    // ------------------------------------------------------ 一整局跑到结束
    std::printf("\n== 自动对打到 BATTLE_OVER ==\n");
    {
        TestClient b;
        check(b.connect_to(port), "第二个连接（solo 下是另一局）");
        check(b.send(proto::Command::INIT_BATTLE_JSON, 1, init012_lineup()), "发送阵容");

        bool finished = false;
        int turns = 0;
        constexpr int kMaxTurns = 400;  // 一步 = 一条待输入或一条结束
        std::size_t cursor = 0;
        for (; turns < kMaxTurns; ++turns) {
            // 等到有"需要反应的新消息"（游标之后）
            const bool got = b.pump_until([&] { return b.has_pending_trigger(cursor); }, 5000);
            if (!got) {
                break;
            }
            proto::Command trig = proto::Command::INVALID;
            std::string payload;
            if (!b.take_next_trigger(cursor, trig, payload)) {
                break;
            }
            if (trig == proto::Command::BATTLE_OVER) {
                finished = true;
                break;
            }
            if (!auto_play_one(b, payload)) {
                // 自动应答没得可选 = 该玩家已经没有合法动作。打印出来，
                // 免得把"引擎没结束对局"和"测试不会应答"混成一个失败。
                std::printf("  [info] 自动应答无可用动作，停在第 %d 步。载荷：\n%s\n", turns,
                            payload.c_str());
                break;
            }
        }

        // ⚠️ 注意这条为什么能过：引擎**没有**"一方精灵全灭 → 结算败北"的判定，
        //    打到全灭会卡在"死后选择"要求换一个不存在的精灵。服务端在
        //    on_fsm_paused 里检测"等着输入但一个合法动作都没有"并兜底结束
        //    （reason=engine_no_legal_action，服务端日志同时打 ERROR）。
        //    也就是说这里验证的是**服务端不把玩家挂死**，不是"引擎会正常结束对局"。
        //    引擎侧的正确修法属于领域语义（败北判定口径），另立任务。
        check(finished, "自动对打抵达 BATTLE_OVER（回合数 " + std::to_string(turns) + "）");
        check(!b.bad_frame(), "整局没有非法帧");

        const std::string* over = b.last_payload(proto::Command::BATTLE_OVER);
        if (over != nullptr) {
            const auto doc = nlohmann::json::parse(*over);
            const int winner = doc.value("winner", -99);
            const std::string reason = doc.value("reason", std::string("?"));
            check(winner == 0 || winner == 1, "BATTLE_OVER 给出胜者（winner=" +
                                                  std::to_string(winner) + "）");
            check(doc.contains("snapshot"), "BATTLE_OVER 内嵌最终快照");
            check(reason == "normal" || reason == "engine_no_legal_action",
                  "BATTLE_OVER 说明结束原因（reason=" + reason + "）");
            if (reason == "engine_no_legal_action") {
                std::printf("  [note] 本局由服务端兜底结束：引擎在一方全灭后卡在「死后选择」。\n");
            }
            // 败者（全灭方）应当就是判负方
            const int alive0 = doc["alive"][0].get<int>();
            const int alive1 = doc["alive"][1].get<int>();
            check((alive0 == 0) != (alive1 == 0), "结束时恰有一方精灵全灭（alive=" +
                                                      std::to_string(alive0) + "/" +
                                                      std::to_string(alive1) + "）");
        }
        // 事件带序号应当全局单调递增（客户端据此判断有没有漏收）
        int last_seq = 0;
        bool monotonic = true;
        for (const auto& f : b.frames()) {
            if (f.command != proto::Command::TAPE) {
                continue;
            }
            const auto doc = nlohmann::json::parse(f.payload);
            if (doc.value("from", 0) != last_seq + 1) {
                monotonic = false;
            }
            last_seq = doc.value("to", 0);
        }
        check(monotonic, "事件带序号连续无缺口（客户端可据此发现漏收）");
        check(last_seq > 0, "整局事件带非空（共 " + std::to_string(last_seq) + " 个时序采样）");
    }

    // ---------------------------------------------------------------- 收尾
    std::printf("\n== 连接断开后对局被回收（无泄漏）==\n");
    {
        // 显式断开（而不是等析构）：验证"连接断开 → 座位腾空 → 房间回收"这条路径。
        // TestClient 不可拷贝（持有 fd），所以只能这样收尾。
        c.disconnect();
    }
    bool recycled = false;
    for (int i = 0; i < 40; ++i) {
        if (service.room_count() == 0) {
            recycled = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    check(recycled, "所有连接断开后房间被回收（room_count=" +
                        std::to_string(service.room_count()) + "）");

    service.stop();  // 停所有 worker 的事件循环、join 线程、回收房间与战斗池

    std::printf("\n%s（失败项 %d）\n", g_failed == 0 ? "全部通过" : "存在失败", g_failed);
    return g_failed == 0 ? 0 : 1;
}
