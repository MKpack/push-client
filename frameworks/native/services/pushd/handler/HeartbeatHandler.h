#pragma once

#include "../protocol/PushProtocol.h"

namespace android::pushd {

class HeartbeatHandler final {
public:
    [[nodiscard]] static protocol::Frame buildRequest();
    [[nodiscard]] static bool isValidReply(const protocol::Frame& frame);
};

}  // namespace android::pushd