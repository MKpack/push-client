#pragma once

#include <optional>
#include <string_view>

#include "../protocol/PushProtocol.h"
#include "../protocol/FrameCode.h"

namespace android::pushd {

class SessionOpenHandler final {
public:
    [[nodiscard]] static std::optional<protocol::Frame> buildRequest(
            std::string_view deviceId);

    [[nodiscard]] static std::optional<ResultCode> parseResult(const protocol::Frame& frame);
};

}  // namespace android::pushd