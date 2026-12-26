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

std::optional<ResultCode> SessionOpenHandler::parseResult(
        const protocol::Frame& frame) {
    if (frame.type == protocol::FrameType::SessionReady) {
        return frame.body.empty() ? std::optional<ResultCode>{ResultCode::Ok} : std::nullopt;
    }

    if (frame.type != protocol::FrameType::SessionRejected ||
        frame.body.size() != protocol::kResultCodeSize) {
        return std::nullopt;
    }

    const auto code = static_cast<ResultCode>(
            (static_cast<std::uint16_t>(frame.body[0]) << 8) | frame.body[1]);

    if (code == ResultCode::DeviceNotRegistered || code == ResultCode::TemporarilyUnavailable) {
        return code;
    }
    return std::nullopt;
}

}  // namespace android::pushd