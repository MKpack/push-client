#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../protocol/PushProtocol.h"

namespace android::pushd {

class PushConnection final {
public:
    enum class ReceiveStatus {
        FrameReady,         // 成功解出一帧
        WouldBlock,         // 暂时没有更对哦数据
        PeerClosed,         // 对端关闭连接
        InvalidFrame,       // 帧头非法
        IoError,            // 当前socket无效，IO错误
    };

    PushConnection() = default;
    ~PushConnection();

    PushConnection(const PushConnection&) = delete;
    PushConnection& operator=(const PushConnection&) = delete;

    [[nodiscard]] bool connectTo(const char* serverIp, std::uint16_t port);
    void close();

    int fd() const { return mFd; }

    [[nodiscard]] bool sendFrame(const protocol::Frame& frame);

    [[nodiscard]] ReceiveStatus receiveFrame(protocol::Frame& frame);

private:
    int mFd = -1;
    std::vector<std::uint8_t> mReceiveBuffer;
    std::size_t mReadOffset = 0;
};
}



