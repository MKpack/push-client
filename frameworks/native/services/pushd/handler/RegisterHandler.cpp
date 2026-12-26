#include "RegisterHandler.h"

#include <cstdint>
#include <vector>

#include "../protocol/FrameCode.h"

namespace android::pushd {

std::optional<protocol::Frame> RegisterHandler::buildRequest(
        std::string_view installUuid) {
    if (installUuid.size() != protocol::kInstallUuidSize) {
        return std::nullopt;
    }

    return protocol::Frame{
        protocol::FrameType::DeviceRegister,
        std::vector<std::uint8_t>(installUuid.begin(), installUuid.end()),
    };
}

std::optional<RegisterHandler::DeviceRegisterReply> RegisterHandler::parseResult(
        const protocol::Frame& frame) {
    if (frame.type != protocol::FrameType::DeviceRegisterResult ||
        frame.body.size() < protocol::kResultCodeSize) {
        return std::nullopt;
    }

    const auto code = static_cast<ResultCode>(
            (static_cast<std::uint16_t>(frame.body[0]) << 8) | frame.body[1]);

    if (code == ResultCode::Ok && frame.body.size() == protocol::kResultCodeSize + protocol::kDeviceIdSize) {
        std::string deviceId(
            reinterpret_cast<const char*>(frame.body.data() + protocol::kResultCodeSize),
            protocol::kDeviceIdSize);
        return DeviceRegisterReply{code, std::move(deviceId)};
    }

    if (code == ResultCode::TemporarilyUnavailable &&
        frame.body.size() == protocol::kResultCodeSize) {
        return DeviceRegisterReply{ResultCode::TemporarilyUnavailable, {}};
    }

    return std::nullopt;
}

}  // namespace android::pushd