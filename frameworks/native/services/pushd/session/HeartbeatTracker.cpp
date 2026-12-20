#include "HeartbeatTracker.h"

namespace android::pushd {

HeartbeatTracker::HeartbeatTracker(Clock::duration interval, Clock::duration timeout):
    mInterval(interval), mTimeout(timeout) {}

void HeartbeatTracker::start(Clock::time_point now) {
    mReplyDeadline.reset();
    mNextSendAt = now + mInterval;
}

void HeartbeatTracker::stop() {
    mReplyDeadline.reset();
    mNextSendAt.reset();
}

std::optional<HeartbeatTracker::Clock::time_point> HeartbeatTracker::nextDeadline() const{
    return mReplyDeadline ? mReplyDeadline : mNextSendAt;
}

HeartbeatTracker::TimerAction HeartbeatTracker::checkTimer(Clock::time_point now) const {
    // 目前的时间超过了斩杀时间，返回超时
    if (mReplyDeadline && now >= *mReplyDeadline) {
        return TimerAction::TimedOut;
    }
    // 还没有斩杀时间，但是下一次心跳的时间到了且目前的时间超过了下一次需要心跳的时间，返回需要发送心跳
    if (!mReplyDeadline && mNextSendAt && now >= *mNextSendAt) {
        return TimerAction::SendHeartbeat;
    }
    return TimerAction::None;
}

void HeartbeatTracker::onSent(Clock::time_point now) {
    mNextSendAt.reset();
    mReplyDeadline = now + mTimeout;
}

bool HeartbeatTracker::onReply(Clock::time_point now) {
    if (!mReplyDeadline) {
        return false;
    }
    // 清空斩杀时间并设置下一次发送心跳的时间
    mReplyDeadline.reset();
    mNextSendAt = now + mInterval;
    return true;
}
}   // namespace android::pushd