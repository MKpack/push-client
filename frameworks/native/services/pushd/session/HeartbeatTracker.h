#pragma once

#include <chrono>
#include <optional>

namespace android::pushd {

class HeartbeatTracker final {
public:
    using Clock = std::chrono::steady_clock;

    enum class TimerAction {
        None,           // 还没到时间
        SendHeartbeat,  // 到了发送间隔，需要发送HEARTBEAT
        TimedOut,       // 等待 HEARTBEAT_REPLY 超时，需要断连重连
    };

    HeartbeatTracker(Clock::duration interval, Clock::duration timeout);

    // 会话上线后调用，安排第一次心跳
    void start(Clock::time_point now);

    // 断连或离开online状态时调用，清空全部记时
    void stop();

    // 返回最早需要唤醒的时间点（供外层 timerfd 设置）
    [[nodiscard]] std::optional<Clock::time_point> nextDeadline() const;

    // 定时器触发时查询当前应执行的动作
    [[nodiscard]] TimerAction checkTimer(Clock::time_point now) const;
    
    // HEARTBEAT 帧发送成功后调用，切入等待回包超时计时
    void onSent(Clock::time_point now);

    // 收到 HEARTBEAT_REPLY 时调用；若当前未在等回包则返回 false
    [[nodiscard]] bool onReply(Clock::time_point now);
private:
    // duration是时间段，time_point是时间戳
    Clock::duration mInterval;
    Clock::duration mTimeout;
    std::optional<Clock::time_point> mNextSendAt;
    std::optional<Clock::time_point> mReplyDeadline;
};
}   // namespace android::pushd