#include "PushConnection.h"

#include <arpa/inet.h>
#include <cerrno>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace android::pushd {

PushConnection::~PushConnection() {
    close();
}

// 请求建立tcp连接
bool PushConnection::connectTo(const char *serverIp, std::uint16_t port) {
    close();
    // 填写服务端IPv4地址与端口
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);     // 把端口转为网络字节序
    // 把ip文本转换成二进制地址
    if (serverIp == nullptr ||
        inet_pton(AF_INET, serverIp, &address.sin_addr) != 1) {
            return false;
    }

    // 创建tcp socket
    mFd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (mFd < 0)    return false;

    // 设置5s的发送超时
    const timeval timeout{5, 0}; // 秒， 微秒
    // 先set超时，然后connect
    if (setsockopt(mFd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) < 0 ||
        ::connect(mFd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) < 0) {
        close();
        return false;
    }

    return true;
}

// 关闭tcp连接
void PushConnection::close() {
    if (mFd >= 0) {
        ::close(mFd);
        mFd = -1;
    }
    mReceiveBuffer.clear();
    mReadOffset = 0;
}

// 发送数据帧
bool PushConnection::sendFrame(const protocol::Frame &frame) {
    if (mFd < 0) return false;
    // 把数据帧编码成字节流
    const auto bytes = protocol::encodeFrame(frame);
    if (!bytes) return false;

    // 发送数据帧，一次可能发不完所以记录一个offset
    // static_cast就是个强转
    std::size_t offset = 0;
    while (offset < bytes->size()) {
        const ssize_t count = send(mFd, bytes->data() + offset, bytes->size() - offset, MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;

        offset += static_cast<std::size_t>(count);
    }

    return true;
}

// 接收数据帧
PushConnection::ReceiveStatus PushConnection::receiveFrame(protocol::Frame& frame) {
    if (mFd < 0) return ReceiveStatus::IoError;

    std::uint8_t incoming[4096];

    for (;;) {
        // mReadOffset指向缓冲区未消费的开始位置
        const std::size_t pending = mReceiveBuffer.size() - mReadOffset;
        if (pending != 0) {
            // 消费了多长的数据
            std::size_t consumed = 0;
            // 调用decodeFrame解码数据
            const auto status = protocol::decodeFrame(
                mReceiveBuffer.data() + mReadOffset, pending, frame, consumed);
            // 如果状态为Complete，即这一帧已经完整，把标志移动到这一帧末尾 （这里为什么不直接删除，因为直接erase删除会把后面所有的数据全部往前挪动，这里设计了性能优化）
            if (status == protocol::DecodeStatus::Complete) {
                mReadOffset += consumed;
                // 这里就是如果只有这一帧，那就直接清除即可
                if (mReadOffset == mReceiveBuffer.size()) {
                    mReceiveBuffer.clear();
                    mReadOffset = 0;
                }
                return ReceiveStatus::FrameReady;
            }
            if (status == protocol::DecodeStatus::InvaildHeader) {
                return ReceiveStatus::InvalidFrame;
            }
        }

        // 读出帧数据放入incoming中
        const ssize_t count = recv(mFd, incoming, sizeof(incoming), MSG_DONTWAIT);
        if (count < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return ReceiveStatus::WouldBlock;
            }
            return ReceiveStatus::IoError;
        }

        if (count == 0) {
            return pending == 0 ? ReceiveStatus::PeerClosed : ReceiveStatus::InvalidFrame;
        }

        // 把前面的僵尸帧给删除，后面的数据自动到数据头部 （垃圾回收机制）
        if (mReadOffset != 0) {
            mReceiveBuffer.erase(
                mReceiveBuffer.begin(), mReceiveBuffer.begin() + mReadOffset);
            mReadOffset = 0;
        }

        // 把最新读取的数据插入到末尾
        mReceiveBuffer.insert(mReceiveBuffer.end(), incoming, incoming + count);
    }
}

}   // namespace android::pushd