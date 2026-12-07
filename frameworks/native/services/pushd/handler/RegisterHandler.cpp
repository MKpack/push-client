#include "RegisterHandler.h"

#include <cstdint>
#include <vector>

#include "../protocol/FrameCode.h"

namespace android::pushd {

std::optional<protocol::Frame> RegisterHandler::buildRequest(
        std::string_view deviceId) {
    if (deviceId.size() != protocol::kDeviceIdSize) {
        return std::nullopt;
    }

    return protocol::Frame{
        protocol::FrameType::DeviceRegister,
        std::vector<std::uint8_t>(deviceId.begin(), deviceId.end()),
    };
}

RegisterHandler::Result RegisterHandler::parseResult(
        const protocol::Frame& frame) {
    if (frame.type != protocol::FrameType::DeviceRegisterResult ||
        frame.body.size() != protocol::kResultCodeSize) {
        return Result::InvalidReply;
    }

    const auto code = static_cast<ResultCode>(
            (static_cast<std::uint16_t>(frame.body[0]) << 8) | frame.body[1]);

    if (code == ResultCode::Ok) return Result::Registered;
    if (code == ResultCode::TemporarilyUnavailable) {
        return Result::TemporarilyUnavailable;
    }
    return Result::InvalidReply;
}

}  // namespace android::pushd