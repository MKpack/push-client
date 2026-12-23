#include "PushMessageHandler.h"

#include <cstddef>
#include <vector>

namespace android::pushd {
namespace {

constexpr std::size_t kMsgIdSize = 8;
constexpr std::size_t kPkgLenSize = 2;
constexpr std::size_t kMinDeliverBodySize = kMsgIdSize + kPkgLenSize;

}   // namespace
std::optional<PushMessage> PushMessageHandler::parseDeliver(const protocol::Frame &frame) {
    // 类型不对或者帧长度不够丢弃
    if (frame.type != protocol::FrameType::PushDeliver ||
        frame.body.size() < kMinDeliverBodySize) {
        return std::nullopt;
    }
    std::uint64_t msgId = 0;
    for (std::size_t i = 0; i < kMsgIdSize; i++) {
        msgId = (msgId << 8) | static_cast<std::uint64_t>(frame.body[i]);
    }

    const std::size_t pkgLen = (static_cast<std::size_t>(frame.body[kMsgIdSize]) << 8) |
        static_cast<std::size_t>(frame.body[kMsgIdSize + 1]);
    
    if (kMinDeliverBodySize + pkgLen > frame.body.size()) {
        return std::nullopt;
    }

    const char* data = reinterpret_cast<const char*>(frame.body.data());
    PushMessage msg{};
    msg.msgId = msgId;
    msg.targetPkg.assign(data + kMinDeliverBodySize, pkgLen);
    msg.payload.assign(
            data + kMinDeliverBodySize + pkgLen,
            frame.body.size() - kMinDeliverBodySize - pkgLen);
    return msg;
}

protocol::Frame PushMessageHandler::buildAck(std::uint64_t msgId) {
    std::vector<std::uint8_t> body(kMsgIdSize);
    for (std::size_t i = 0; i < kMsgIdSize; ++i) {
        body[kMsgIdSize - 1 - i] = static_cast<std::uint8_t>(msgId >> (i * 8));
    }
    return protocol::Frame{protocol::FrameType::PushAck, std::move(body)};
}
}   // namespace android::pushd