#define LOG_TAG "pushd"

#include "SessionController.h"

#include <algorithm>

#include <android-base/logging.h>

#include "../handler/HeartbeatHandler.h"
#include "../handler/RegisterHandler.h"
#include "../handler/SessionOpenHandler.h"
#include "../handler/PushMessageHandler.h"
#include "../handler/AppRegisterHandler.h"


namespace android::pushd {

SessionController::SessionController(PushConnection& connection)
    : mConnection(connection) {}

// 在连接前判断uuid是否已经落盘存在了
bool SessionController::prepareBeforeConnect() {
    if (mInstallUuid.empty() && !mRegistrationStore.loadOrCreateInstallUuid(mInstallUuid)) {
        LOG(WARNING) << "failed to load or create install_uuid";
        return false;
    }
    return true;
}

bool SessionController::onConnected(Clock::time_point now) {
    // 原地构造一个session
    mSession.emplace();
    mReplyDeadline.reset();
    mHeartbeat.stop();

    // 加载deviceId如果存在就说明注册了，直接发上线的请求；如果不存在就发请求注册并上线
    switch (mRegistrationStore.loadDeviceId(mDeviceId)) {
        case DeviceRegistrationStore::ReadState::Registered:
            return sendSessionOpenRequest(now);
        case DeviceRegistrationStore::ReadState::UnRegistered:
            mDeviceId.clear();
            return sendRegisterRequest(now);
        case DeviceRegistrationStore::ReadState::IoError:
            LOG(WARNING) << "failed to read persisted device_id";
            return false;
    }
    return false;
}

void SessionController::onDisconnected() {
    mSession.reset();
    mReplyDeadline.reset();
    mHeartbeat.stop();
    mPendingAppRegisters.clear();
}

bool SessionController::onFrame(const protocol::Frame& frame, Clock::time_point now) {
    switch (frame.type) {
        case protocol::FrameType::DeviceRegisterResult:
            return handleRegisterResult(frame, now);
        case protocol::FrameType::SessionReady:
        case protocol::FrameType::SessionRejected:
            return handleSessionOpenResult(frame, now);
        case protocol::FrameType::HeartbeatReply:
            return handleHeartbeatReply(frame, now);
        case protocol::FrameType::PushDeliver:
            return handlePushDeliver(frame);
        case protocol::FrameType::AppRegisterResult:
            return handleAppRegisterResult(frame);
        default:
            LOG(WARNING) << "unexpected frame type " << static_cast<int>(frame.type);
            return false;
    }
}

bool SessionController::onTimer(Clock::time_point now) {
    if (mReplyDeadline && now >= *mReplyDeadline) {
        LOG(WARNING) << "registration or session open reply timed out";
        return false;
    }

    if (!mSession || mSession->state() != DeviceSession::State::Online) {
        return true;
    }

    switch (mHeartbeat.checkTimer(now)) {
        case HeartbeatTracker::TimerAction::None:
            return true;
        case HeartbeatTracker::TimerAction::TimedOut:
            LOG(WARNING) << "heartbeat reply timed out";
            return false;
        case HeartbeatTracker::TimerAction::SendHeartbeat:
            if (!mConnection.sendFrame(HeartbeatHandler::buildRequest())) {
                LOG(WARNING) << "failed to send HEARTBEAT";
                return false;
            }
            mHeartbeat.onSent(now);
            LOG(INFO) << "sent HEARTBEAT: deviceId=" << mDeviceId;
            return true;
    }
    return true;
}


std::optional<SessionController::Clock::time_point> SessionController::nextDeadline() const {
    const auto heartbeatDeadline = mHeartbeat.nextDeadline();
    if (mReplyDeadline && heartbeatDeadline) {
        return std::min(*mReplyDeadline, *heartbeatDeadline);
    }
    return mReplyDeadline ? mReplyDeadline : heartbeatDeadline;
}

bool SessionController::sendRegisterRequest(Clock::time_point now) {
    const auto request = RegisterHandler::buildRequest(mInstallUuid);
    if (!mSession || !request || !mSession->beginRegistration()) return false;

    if (!mConnection.sendFrame(*request)) {
        LOG(WARNING) << "failed to send DEVICE_REGISTER";
        return false;
    }

    mReplyDeadline = now + kReplyTimeout;
    return true;
}

bool SessionController::sendSessionOpenRequest(Clock::time_point now) {
    const auto request = SessionOpenHandler::buildRequest(mDeviceId);
    if (!mSession || !request || !mSession->beginSessionOpen()) return false;

    if (!mConnection.sendFrame(*request)) {
        LOG(WARNING) << "failed to send SESSION_OPEN";
        return false;
    }

    mReplyDeadline = now + kReplyTimeout;
    return true;
}

bool SessionController::handleRegisterResult(
        const protocol::Frame& frame, Clock::time_point now) {
    if (!mSession || mSession->state() != DeviceSession::State::WaitingForRegisterResult) {
        LOG(WARNING) << "unexpected DEVICE_REGISTER_RESULT";
        return false;
    }

    const auto reply = RegisterHandler::parseResult(frame);
    if (!reply) {
        LOG(WARNING) << "invalid DEVICE_REGISTER_RESULT";
        return false;
    }
    switch (reply->code) {
        case ResultCode::Ok:
            break;
        case ResultCode::TemporarilyUnavailable:
            LOG(WARNING) << "registration temporarily unavailable (2001)";
            return false;
        default:
            LOG(WARNING) << "unexpected DEVICE_REGISTER_RESULT code: "
                         << static_cast<std::uint16_t>(reply->code);
            return false;
    }

    if (!mRegistrationStore.saveDeviceId(reply->deviceId)) {
        LOG(WARNING) << "failed to save device_id";
        return false;
    }

    mDeviceId = reply->deviceId;
    if (!mSession->completeRegistrationAndMarkOnline()) return false;

    mReplyDeadline.reset();
    mHeartbeat.start(now);
    LOG(INFO) << "DEVICE_REGISTERED_AND_ONLINE: deviceId=" << mDeviceId;
    return true;
}

bool SessionController::handleSessionOpenResult(
        const protocol::Frame& frame, Clock::time_point now) {
    if (!mSession || mSession->state() != DeviceSession::State::WaitingForSessionResult) {
        LOG(WARNING) << "unexpected session open reply";
        return false;
    }

    const auto reply = SessionOpenHandler::parseResult(frame);
    if (!reply) {
        LOG(WARNING) << "invalid session open reply";
        return false;
    }
    switch (*reply) {
        case ResultCode::Ok:
            if (!mSession->markOnline()) return false;
            mReplyDeadline.reset();
            mHeartbeat.start(now);
            LOG(INFO) << "SESSION_READY: deviceId=" << mDeviceId;
            return true;

        case ResultCode::DeviceNotRegistered:
            if (!mRegistrationStore.clearDeviceId()) {
                LOG(WARNING) << "failed to clear persisted device_id";
                return false;
            }
            mDeviceId.clear();
            if (!mSession->rejectSessionOpen() || mSession->registrationAttempted()) {
                LOG(WARNING) << "server still reports device unregistered (1001)";
                return false;
            }
            LOG(INFO) << "device no longer registered (1001), registering again";
            return sendRegisterRequest(now);

        case ResultCode::TemporarilyUnavailable:
            LOG(WARNING) << "session open temporarily unavailable (2001)";
            return false;

        default:
            LOG(WARNING) << "unexpected SESSION_OPEN_RESULT code: "
                         << static_cast<std::uint16_t>(*reply);
            return false;
    }
    return false;
}

bool SessionController::handleHeartbeatReply(
        const protocol::Frame& frame, Clock::time_point now) {
    if (!mSession || mSession->state() != DeviceSession::State::Online ||
        !HeartbeatHandler::isValidReply(frame) || !mHeartbeat.onReply(now)) {
        LOG(WARNING) << "unexpected or invalid HEARTBEAT_REPLY";
        return false;
    }
    LOG(INFO) << "received HEARTBEAT_REPLY: deviceId=" << mDeviceId;
    return true;
}

bool SessionController::handlePushDeliver(const protocol::Frame& frame) {
    if (!mSession || mSession->state() != DeviceSession::State::Online) {
        LOG(WARNING) << "unexpected PUSH_DELIVER before online";
        return false;
    }

    const auto msg = PushMessageHandler::parseDeliver(frame);
    if (!msg) {
        LOG(WARNING) << "invalid PUSH_DELIVER frame";
        return false;
    }

    LOG(INFO) << "PUSH_DELIVER received: msgId=" << msg->msgId
              << ", targetPkg=" << msg->targetPkg
              << ", payload=" << msg->payload;

    if (!mConnection.sendFrame(PushMessageHandler::buildAck(msg->msgId))) {
        LOG(WARNING) << "failed to send PUSH_ACK: msgId=" << msg->msgId;
        return false;
    }
    return true;
}


std::optional<std::uint32_t> SessionController::registerApp(
        std::string_view appKey, std::string_view pkg) {
    if (!mSession || mSession->state() != DeviceSession::State::Online) {
        LOG(WARNING) << "cannot register app while offline: pkg=" << pkg;
        return std::nullopt;
    }

    const std::uint32_t requestId = mNextAppRequestId++;
    const auto request = AppRegisterHandler::buildRequest(requestId, appKey, pkg);
    if (!request) {
        LOG(WARNING) << "invalid app registration parameters: pkg=" << pkg;
        return std::nullopt;
    }

    if (!mConnection.sendFrame(*request)) {
        LOG(WARNING) << "failed to send APP_REGISTER: requestId=" << requestId
                     << ", pkg=" << pkg;
        return std::nullopt;
    }

    mPendingAppRegisters.emplace(
            requestId, PendingAppRegister{std::string(appKey), std::string(pkg)});
    LOG(INFO) << "sent APP_REGISTER: requestId=" << requestId << ", pkg=" << pkg;
    return requestId;
}

bool SessionController::handleAppRegisterResult(const protocol::Frame& frame) {
    if (!mSession || mSession->state() != DeviceSession::State::Online) {
        LOG(WARNING) << "unexpected APP_REGISTER_RESULT before online";
        return false;
    }

    const auto reply = AppRegisterHandler::parseResult(frame);
    if (!reply) {
        LOG(WARNING) << "invalid APP_REGISTER_RESULT frame";
        return false;
    }

    // TODO 以后还可以接入多线程，更快
    const auto it = mPendingAppRegisters.find(reply->requestId);
    if (it == mPendingAppRegisters.end()) {
        LOG(WARNING) << "ignoring unknown APP_REGISTER_RESULT: requestId=" << reply->requestId;
        return true;
    }
    const std::string pkg = it->second.pkg;
    mPendingAppRegisters.erase(it);

    switch (reply->code) {
        case ResultCode::Ok:
            LOG(INFO) << "APP_REGISTERED: requestId=" << reply->requestId
                      << ", pkg=" << pkg << ", token=" << reply->token;
            // TODO: 接入 Binder 后在这里回调 IPushDaemonCallback::onAppRegisterResult
            return true;
        case ResultCode::AppAuthFailed:
            LOG(WARNING) << "APP_REGISTER rejected (1002): requestId=" << reply->requestId
                         << ", pkg=" << pkg;
            return true;
        case ResultCode::TemporarilyUnavailable:
            LOG(WARNING) << "APP_REGISTER temporarily unavailable (2001): requestId="
                         << reply->requestId << ", pkg=" << pkg;
            return true;
        default:
            LOG(WARNING) << "unexpected APP_REGISTER_RESULT code: "
                         << static_cast<std::uint16_t>(reply->code);
            return false;
    }
    return false;
}

} // namespace android::pushd