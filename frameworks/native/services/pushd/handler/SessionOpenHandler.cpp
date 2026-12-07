#include "SessionOpenHandler.h"

#include <cstdint>
#include <vector>

#include "../protocol/FrameCode.h"

namespace android::pushd {

std::optional<protocol::Frame> SessionOpenHandler::buildRequest(
        std::string_view deviceId) {
    if (deviceId.size() != protocol::kDeviceIdSize) {
        return std::nullopt;
    }

    return protocol::Frame{
        protocol::FrameType::SessionOpen,
        std::vector<std::uint8_t>(deviceId.begin(), deviceId.end()),
    };
}

SessionOpenHandler::Result SessionOpenHandler::parseResult(
        const protocol::Frame& frame) {
    if (frame.type == protocol::FrameType::SessionReady) {
        return frame.body.empty() ? Result::Ready : Result::InvalidReply;
    }

    if (frame.type != protocol::FrameType::SessionRejected ||
        frame.body.size() != protocol::kResultCodeSize) {
        return Result::InvalidReply;
    }

    const auto code = static_cast<ResultCode>(
            (static_cast<std::uint16_t>(frame.body[0]) << 8) | frame.body[1]);

    if (code == ResultCode::DeviceNotRegistered) {
        return Result::DeviceNotRegistered;
    }
    if (code == ResultCode::TemporarilyUnavailable) {
        return Result::TemporarilyUnavailable;
    }
    return Result::InvalidReply;
}

}  // namespace android::pushd