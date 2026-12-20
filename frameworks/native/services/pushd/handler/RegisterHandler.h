#pragma once

#include <optional>
#include <string_view>
#include <string>

#include "../protocol/PushProtocol.h"

namespace android::pushd {

class RegisterHandler final {
public:
    enum class Result {
        Registered,
        TemporarilyUnavailable,
        InvalidReply,
    };

    struct Reply {
        Result status;
        std::string deviceId;
    };

    [[nodiscard]] static std::optional<protocol::Frame> buildRequest(
            std::string_view installUuid);

    [[nodiscard]] static Reply parseResult(const protocol::Frame& frame);
};

}  // namespace android::pushd