#define LOG_TAG "pushd"

#include "SessionController.h"

#include <algorithm>

#include <android-base/logging.h>

#include "../handler/HeartbeatHandler.h"
#include "../handler/RegisterHandler.h"
#include "../handler/SessionOpenHandler.h"
#include "../handler/PushMessageHandler.h"


namespace android::pushd {

SessionController::SessionController(PushConnection& connection)
    : mConnection(connection) {}

bool SessionController::prepareBeforeConnect() {
    if (mInstallUuid.empty() && !mRegistrationStore.loadOrCreateInstallUuid(mInstallUuid)) {
        LOG(WARNING) << "failed to load or create install_uuid";
        return false;
    }
    return true;
}

bool SessionController::onConnected(Clock::time_point now) {
    mSession.emplace();
    mReplyDeadline.reset();
    mHeartbeat.stop();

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
    switch (reply.status) {
        case RegisterHandler::Result::Registered:
            break;
        case RegisterHandler::Result::TemporarilyUnavailable:
            LOG(WARNING) << "registration temporarily unavailable (2001)";
            return false;
        case RegisterHandler::Result::InvalidReply:
            LOG(WARNING) << "invalid DEVICE_REGISTER_RESULT";
            return false;
    }

    if (!mRegistrationStore.saveDeviceId(reply.deviceId)) {
        LOG(WARNING) << "failed to save device_id";
        return false;
    }

    mDeviceId = reply.deviceId;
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

    switch (SessionOpenHandler::parseResult(frame)) {
        case SessionOpenHandler::Result::Ready:
            if (!mSession->markOnline()) return false;
            mReplyDeadline.reset();
            mHeartbeat.start(now);
            LOG(INFO) << "SESSION_READY: deviceId=" << mDeviceId;
            return true;

        case SessionOpenHandler::Result::DeviceNotRegistered:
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

        case SessionOpenHandler::Result::TemporarilyUnavailable:
            LOG(WARNING) << "session open temporarily unavailable (2001)";
            return false;

        case SessionOpenHandler::Result::InvalidReply:
            LOG(WARNING) << "invalid session open reply";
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

} // namespace android::pushd