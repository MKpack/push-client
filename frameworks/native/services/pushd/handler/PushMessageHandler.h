#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "../protocol/PushProtocol.h"

namespace android::pushd {
struct PushMessage {
    std::uint64_t msgId;
    std::string targetPkg;
    std::string payload;
};

class PushMessageHandler final{ 
public:
    [[nodiscard]] static std::optional<PushMessage> parseDeliver(const protocol::Frame& frame);
    [[nodiscard]] static protocol::Frame buildAck(std::uint64_t msgId);
};

}   // namespace android::pushd