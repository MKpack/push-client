#pragma once

#include <optional>
#include <string_view>

#include "../protocol/PushProtocol.h"

namespace android::pushd {

class SessionOpenHandler final {
public:
    enum class Result {
        Ready,
        DeviceNotRegistered,
        TemporarilyUnavailable,
        InvalidReply,
    };

    [[nodiscard]] static std::optional<protocol::Frame> buildRequest(
            std::string_view deviceId);

    [[nodiscard]] static Result parseResult(const protocol::Frame& frame);
};

}  // namespace android::pushd