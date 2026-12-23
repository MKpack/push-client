#pragma once

#include <chrono>
#include <optional>
#include <string>

#include "../protocol/PushProtocol.h"
#include "../transport/PushConnection.h"
#include "../storage/DeviceRegistrationStore.h"
#include "DeviceSession.h"
#include "HeartbeatTracker.h"

namespace android::pushd {
// 负责单条 TCP 连接上的协议状态机编排（注册、会话恢复、心跳与帧分发）
class SessionController final {
public:
    using Clock = std::chrono::steady_clock;

    explicit SessionController(PushConnection &connection);

    // 建连前调用：确保本地 install_uuid 已生成并落盘
    [[nodiscard]] bool prepareBeforeConnect();

    // TCP 建连成功/断开时使用
    [[nodiscard]] bool onConnected(Clock::time_point now);
    void onDisconnected();

    // 收到完整协议帧 / 定时器到期时调用；返回 false 表示需要断开重连
    [[nodiscard]] bool onFrame(const protocol::Frame& frame, Clock::time_point now);
    [[nodiscard]] bool onTimer(Clock::time_point now);

    // 返回当前会话最早需要被唤醒的时间点（供 PushDaemon 设置 timerfd）
    [[nodiscard]] std::optional<Clock::time_point> nextDeadline() const;

private:
    // 回复超时时间10s
    static constexpr auto kReplyTimeout = std::chrono::seconds{10};
    // 心跳间隔30s
    static constexpr auto kHeartbeatInterval = std::chrono::seconds{30};
    // 心跳超时时间10s
    static constexpr auto kHeartbeatTimeout = std::chrono::seconds{10};

    [[nodiscard]] bool sendRegisterRequest(Clock::time_point now);
    [[nodiscard]] bool sendSessionOpenRequest(Clock::time_point now);
    [[nodiscard]] bool handleRegisterResult(const protocol::Frame& frame, Clock::time_point now);
    [[nodiscard]] bool handleSessionOpenResult(const protocol::Frame& frame, Clock::time_point now);
    [[nodiscard]] bool handleHeartbeatReply(const protocol::Frame& frame, Clock::time_point now);
    [[nodiscard]] bool handlePushDeliver(const protocol::Frame& frame);

    PushConnection& mConnection;
    DeviceRegistrationStore mRegistrationStore;
    HeartbeatTracker mHeartbeat{kHeartbeatInterval, kHeartbeatTimeout};

    std::string mInstallUuid;
    std::string mDeviceId;
    std::optional<DeviceSession> mSession;
    std::optional<Clock::time_point> mReplyDeadline;
};
}