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

RegisterHandler::Reply RegisterHandler::parseResult(
        const protocol::Frame& frame) {
    if (frame.type != protocol::FrameType::DeviceRegisterResult ||
        frame.body.size() < protocol::kResultCodeSize) {
        return {Result::InvalidReply, {}};
    }

    const auto code = static_cast<ResultCode>(
            (static_cast<std::uint16_t>(frame.body[0]) << 8) | frame.body[1]);

    if (code == ResultCode::Ok) {
        if (frame.body.size() != protocol::kResultCodeSize + protocol::kDeviceIdSize) {
            return {Result::InvalidReply, {}};
        }
        std::string deviceId(
            reinterpret_cast<const char*>(frame.body.data() + protocol::kResultCodeSize),
            protocol::kDeviceIdSize);
        return {Result::Registered, std::move(deviceId)};
    }

    if (code == ResultCode::TemporarilyUnavailable &&
        frame.body.size() == protocol::kResultCodeSize) {
        return {Result::TemporarilyUnavailable, {}};
    }

    return {Result::InvalidReply, {}};
}

}  // namespace android::pushd