#define LOG_TAG "pushd"

#include "PushDaemon.h"

#include <algorithm>
#include <cerrno>
#include <string_view>
#include <sys/epoll.h>
#include <unistd.h>

#include <android-base/logging.h>

#include "handler/RegisterHandler.h"
#include "handler/SessionOpenHandler.h"

namespace android::pushd {
namespace {

constexpr std::string_view kDeviceId = "550e8400-e29b-41d4-a716-446655440000";
static_assert(kDeviceId.size() == protocol::kDeviceIdSize);

constexpr auto kStopCheckInterval = std::chrono::seconds{1};

}  // namespace

// 核心主循环
int PushDaemon::run() {
    mEpollFd = epoll_create1(EPOLL_CLOEXEC);
    if (mEpollFd < 0) {
        PLOG(ERROR) << "epoll_create1 failed";
        return 1;
    }

    int exitCode = 0;
    // 初始值设为now，让进程启动后立即尝试连接
    // 每次连接失败或断开才会推迟到重连间隔之后
    auto reconnectAt = Clock::now();

    while (mRunning.load()) {
        // 重连逻辑：如果没有连接，且已到达重连时间，则尝试连接
        if (mConnection.fd() < 0 && Clock::now() >= reconnectAt) {
            if (!connectAndStart()) {
                // 如果失败清理会话，设置下次允许重连的时间
                closeConnection();
                reconnectAt = Clock::now() + kReconnectDelay;
            }
        }

        if (!mRunning.load()) break;

        // 计算本轮最晚几点醒
        // 默认定期醒来一次，回到循环开头检查mRunning
        auto wakeAt = Clock::now() + kStopCheckInterval;

        if (mConnection.fd() < 0) {
            // 如果处于断开状态，重连时间更早，就在重连时间点醒来
            wakeAt = std::min(wakeAt, reconnectAt);
        }
        if (mReplyDeadline) {
            // 正在等回包时，如果回包截止时间更早，旧提前到那个时间醒来
            wakeAt = std::min(wakeAt, *mReplyDeadline);
        }

        const auto remaining =
                std::chrono::ceil<std::chrono::milliseconds>(wakeAt - Clock::now());
        const int timeoutMs = static_cast<int>(
                std::max(remaining, std::chrono::milliseconds::zero()).count());

        // 等 socket 事件，或者等到上面算出的时间。
        // count > 0：拿到了 socket 事件。
        // count == 0：本轮等待时间用完，接下来检查是哪一个时间点到了。
        // count < 0：系统调用失败或被信号中断。
        epoll_event event{};
        const int count = epoll_wait(mEpollFd, &event, 1, timeoutMs);
        if (count < 0) {
            // 被信号中断是正常的，继续循环
            if (errno == EINTR) continue;
            PLOG(ERROR) << "epoll_wait failed";
            exitCode = 1;
            break;
        }

        // 检查是否发生请求超时
        const bool replyTimedOut = mReplyDeadline && Clock::now() >= *mReplyDeadline;
        if (replyTimedOut) {
            LOG(WARNING) << "registration or session open reply timed out";
        }

        // 处理连接异常或触发数据读取
        if (replyTimedOut ||
            (count > 0 &&
             (!drainFrames() || (event.events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP))))) {
            closeConnection();
            reconnectAt = Clock::now() + kReconnectDelay;
        }
    }

    closeConnection();
    ::close(mEpollFd);
    mEpollFd = -1;
    return exitCode;
}

void PushDaemon::requestStop() {
    mRunning.store(false);
}

bool PushDaemon::connectAndStart() {
    if (!mConnection.connectTo(kServerIp, kServerPort)) {
        LOG(WARNING) << "failed to connect to " << kServerIp << ':' << kServerPort;
        return false;
    }

    epoll_event event{};
    event.events = EPOLLIN | EPOLLRDHUP;
    event.data.fd = mConnection.fd();
    if (epoll_ctl(mEpollFd, EPOLL_CTL_ADD, mConnection.fd(), &event) < 0) {
        PLOG(ERROR) << "epoll_ctl add failed";
        return false;
    }

    mSession.emplace();

    switch (mRegistrationStore.load(kDeviceId)) {
        case DeviceRegistrationStore::ReadState::Registered:
            return sendSessionOpenRequest();
        case DeviceRegistrationStore::ReadState::UnRegistered:
            return sendRegisterRequest();
        case DeviceRegistrationStore::ReadState::IoError:
            LOG(WARNING) << "failed to read registration marker";
            return false;
    }
    return false;
}

void PushDaemon::closeConnection() {
    if (mConnection.fd() >= 0) {
        epoll_ctl(mEpollFd, EPOLL_CTL_DEL, mConnection.fd(), nullptr);
    }

    mConnection.close();
    mSession.reset();
    mReplyDeadline.reset();
}

bool PushDaemon::sendRegisterRequest() {
    const auto request = RegisterHandler::buildRequest(kDeviceId);
    if (!mSession || !request || !mSession->beginRegistration()) return false;

    if (!mConnection.sendFrame(*request)) {
        LOG(WARNING) << "failed to send DEVICE_REGISTER";
        return false;
    }

    mReplyDeadline = Clock::now() + kReplyTimeout;
    return true;
}

bool PushDaemon::sendSessionOpenRequest() {
    const auto request = SessionOpenHandler::buildRequest(kDeviceId);
    if (!mSession || !request || !mSession->beginSessionOpen()) return false;

    if (!mConnection.sendFrame(*request)) {
        LOG(WARNING) << "failed to send SESSION_OPEN";
        return false;
    }

    mReplyDeadline = Clock::now() + kReplyTimeout;
    return true;
}

bool PushDaemon::drainFrames() {
    using Status = PushConnection::ReceiveStatus;

    protocol::Frame frame{};
    while (mRunning.load()) {
        switch (mConnection.receiveFrame(frame)) {
            case Status::FrameReady:
                if (!dispatchFrame(frame)) return false;
                break;
            case Status::WouldBlock:
                return true;
            case Status::PeerClosed:
                LOG(INFO) << "push server closed the connection";
                return false;
            case Status::InvalidFrame:
                LOG(WARNING) << "invalid or incomplete frame from push server";
                return false;
            case Status::IoError:
                PLOG(WARNING) << "failed to read push connection";
                return false;
        }
    }
    return false;
}

bool PushDaemon::dispatchFrame(const protocol::Frame& frame) {
    switch (frame.type) {
        case protocol::FrameType::DeviceRegisterResult:
            return handleRegisterResult(frame);
        case protocol::FrameType::SessionReady:
        case protocol::FrameType::SessionRejected:
            return handleSessionOpenResult(frame);
        default:
            LOG(WARNING) << "unexpected frame type " << static_cast<int>(frame.type);
            return false;
    }
}

bool PushDaemon::handleRegisterResult(const protocol::Frame& frame) {
    if (!mSession || mSession->state() != DeviceSession::State::WaitingForRegisterResult) {
        LOG(WARNING) << "unexpected DEVICE_REGISTER_RESULT";
        return false;
    }

    switch (RegisterHandler::parseResult(frame)) {
        case RegisterHandler::Result::Registered:
            break;
        case RegisterHandler::Result::TemporarilyUnavailable:
            LOG(WARNING) << "registration temporarily unavailable (2001)";
            return false;
        case RegisterHandler::Result::InvalidReply:
            LOG(WARNING) << "invalid DEVICE_REGISTER_RESULT";
            return false;
    }

    if (!mRegistrationStore.markRegistered(kDeviceId)) {
        LOG(WARNING) << "failed to save registration marker";
        return false;
    }

    return mSession->completeRegistration() && sendSessionOpenRequest();
}

bool PushDaemon::handleSessionOpenResult(const protocol::Frame& frame) {
    if (!mSession || mSession->state() != DeviceSession::State::WaitingForSessionResult) {
        LOG(WARNING) << "unexpected session open reply";
        return false;
    }

    switch (SessionOpenHandler::parseResult(frame)) {
        case SessionOpenHandler::Result::Ready:
            if (!mSession->markOnline()) return false;
            mReplyDeadline.reset();
            LOG(INFO) << "SESSION_READY";
            return true;

        case SessionOpenHandler::Result::DeviceNotRegistered:
            if (!mRegistrationStore.clear()) {
                LOG(WARNING) << "failed to clear registration marker";
                return false;
            }
            if (!mSession->rejectSessionOpen() || mSession->registrationAttempted()) {
                LOG(WARNING) << "server still reports device unregistered (1001)";
                return false;
            }
            LOG(INFO) << "device no longer registered (1001), registering again";
            return sendRegisterRequest();

        case SessionOpenHandler::Result::TemporarilyUnavailable:
            LOG(WARNING) << "session open temporarily unavailable (2001)";
            return false;

        case SessionOpenHandler::Result::InvalidReply:
            LOG(WARNING) << "invalid session open reply";
            return false;
    }
    return false;
}

}  // namespace android::pushd
