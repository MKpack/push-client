#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include "session/SessionController.h"
#include "transport/PushConnection.h"

namespace android::pushd {

class PushDaemon {
public:
    int run();

private:
     using Clock = std::chrono::steady_clock;

    static constexpr const char* kServerIp = "100.66.1.1";
    static constexpr std::uint16_t kServerPort = 9000;
    static constexpr auto kReconnectDelay = std::chrono::seconds{5};

    bool initEventLoop();
    void shutdownEventLoop();
    bool addToEpoll(int fd, std::uint32_t events);

    bool connectAndStart();
    void closeConnection();
    void scheduleReconnect();
    void rearmTimer();

    bool drainFrames();
    void drainTimerFd();
    void drainSignalFd();

    PushConnection mConnection;
    SessionController mController{mConnection};
    std::optional<Clock::time_point> mReconnectAt;

    int mEpollFd = -1;
    int mSignalFd = -1;
    int mTimerFd = -1;
};

}  // namespace android::pushd