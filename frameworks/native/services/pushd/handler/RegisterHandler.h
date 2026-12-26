#pragma once

#include <optional>
#include <string_view>
#include <string>

#include "../protocol/PushProtocol.h"
#include "../protocol/FrameCode.h"

namespace android::pushd {

class RegisterHandler final {
public:

    struct DeviceRegisterReply {
        ResultCode code;
        std::string deviceId;   // 仅status == ResultCode::Ok时有效
    };

    [[nodiscard]] static std::optional<protocol::Frame> buildRequest(
            std::string_view installUuid);

    [[nodiscard]] static std::optional<DeviceRegisterReply> parseResult(const protocol::Frame& frame);
};

}  // namespace android::pushd