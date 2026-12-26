#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "../protocol/FrameCode.h"
#include "../protocol/PushProtocol.h"

namespace android::pushd {
// app安装时向服务端注册，绑定app与设备关系，表示该设备允许该app推送消息
class AppRegisterHandler final{
public:

    struct AppRegisterReply {
        std::uint32_t requestId;
        ResultCode code;
        std::string token;  // 仅 code == ResultCode::Ok 时有效
    };

    [[nodiscard]] static std::optional<protocol::Frame> buildRequest(
        std::uint32_t requestId,
        std::string_view appKey,
        std::string_view pkg);

    [[nodiscard]] static std::optional<AppRegisterHandler::AppRegisterReply> parseResult(const protocol::Frame& frame);
};
}   // namespace android::pushd