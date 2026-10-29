#pragma once
#include <atomic>

namespace android::pushd {
class PushDaemon {
public:
    int run();
    void requestStop();

private: 
    bool connectToServer();
    void closeConnection();

    // 先写死
    static constexpr const char* kServerIp = "100.66.1.1";
    static constexpr int kServerPort = 9000;
    static constexpr int kHeartbeatMs = 30 * 1000;
    static constexpr int kReconnectSec = 5;

    int mEpollFd = -1;
    int mFd = -1;

    static constexpr int kTickSeconds = 30;
    std::atomic<bool> mRunning{true};
};
}   // namespace android::pushd