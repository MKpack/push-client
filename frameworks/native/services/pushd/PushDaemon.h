#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>

#include "session/DeviceRegistrationStore.h"
#include "session/DeviceSession.h"
#include "transport/PushConnection.h"

namespace android::pushd {

class PushDaemon {
public:
    int run();
    void requestStop();

private:
    using Clock = std::chrono::steady_clock;

    static constexpr const char* kServerIp = "100.66.1.1";
    static constexpr std::uint16_t kServerPort = 9000;
    static constexpr auto kReconnectDelay = std::chrono::seconds{5};
    static constexpr auto kReplyTimeout = std::chrono::seconds{10};

    bool connectAndStart();
    void closeConnection();

    bool sendRegisterRequest();
    bool sendSessionOpenRequest();

    bool drainFrames();
    bool dispatchFrame(const protocol::Frame& frame);
    bool handleRegisterResult(const protocol::Frame& frame);
    bool handleSessionOpenResult(const protocol::Frame& frame);

    PushConnection mConnection;
    DeviceRegistrationStore mRegistrationStore;
    std::optional<DeviceSession> mSession;
    std::optional<Clock::time_point> mReplyDeadline;

    int mEpollFd = -1;
    std::atomic<bool> mRunning{true};
};

}  // namespace android::pushd