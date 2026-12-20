#include "HeartbeatHandler.h"

namespace android::pushd {

protocol::Frame HeartbeatHandler::buildRequest() {
    return protocol::Frame{protocol::FrameType::Heartbeat, {}};
}

bool HeartbeatHandler::isValidReply(const protocol::Frame& frame) {
    return frame.type == protocol::FrameType::HeartbeatReply && frame.body.empty();
}

}  // namespace android::pushd