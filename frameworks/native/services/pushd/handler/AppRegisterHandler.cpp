#include "AppRegisterHandler.h"

#include <cstddef>
#include <vector>

namespace android::pushd {
namespace {

constexpr std::size_t kMinReplySize = protocol::kRequestIdSize + protocol::kResultCodeSize;

}  // namespace

std::optional<protocol::Frame> AppRegisterHandler::buildRequest(
        std::uint32_t requestId,
        std::string_view appKey,
        std::string_view pkg) {
    if (appKey.size() != protocol::kAppKeySize || pkg.empty() || pkg.size() > 0xFFFF) {
        return std::nullopt;
    }

    const std::size_t totalSize =
            protocol::kRequestIdSize + appKey.size() + protocol::kPkgLenSize + pkg.size();
    if (totalSize > protocol::kMaxBodySize) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> body;
    body.reserve(totalSize);

    body.push_back(static_cast<std::uint8_t>(requestId >> 24));
    body.push_back(static_cast<std::uint8_t>(requestId >> 16));
    body.push_back(static_cast<std::uint8_t>(requestId >> 8));
    body.push_back(static_cast<std::uint8_t>(requestId));

    body.insert(body.end(), appKey.begin(), appKey.end());

    const auto pkgLen = static_cast<std::uint16_t>(pkg.size());
    body.push_back(static_cast<std::uint8_t>(pkgLen >> 8));
    body.push_back(static_cast<std::uint8_t>(pkgLen));
    body.insert(body.end(), pkg.begin(), pkg.end());

    return protocol::Frame{protocol::FrameType::AppRegister, std::move(body)};
}

std::optional<AppRegisterHandler::AppRegisterReply> AppRegisterHandler::parseResult(const protocol::Frame& frame) {
    if (frame.type != protocol::FrameType::AppRegisterResult ||
        frame.body.size() < kMinReplySize) {
        return std::nullopt;
    }

    const std::uint32_t requestId =
            (static_cast<std::uint32_t>(frame.body[0]) << 24) |
            (static_cast<std::uint32_t>(frame.body[1]) << 16) |
            (static_cast<std::uint32_t>(frame.body[2]) << 8) |
            static_cast<std::uint32_t>(frame.body[3]);

    const auto code = static_cast<ResultCode>(
            (static_cast<std::uint16_t>(frame.body[4]) << 8) | frame.body[5]);

    if (code == ResultCode::Ok && frame.body.size() == kMinReplySize + protocol::kTokenSize) {
        std::string token(
                reinterpret_cast<const char*>(frame.body.data() + kMinReplySize),
                protocol::kTokenSize);
        return AppRegisterReply{requestId, code, std::move(token)};
    }

    if (frame.body.size() == kMinReplySize &&
        (code == ResultCode::AppAuthFailed || code == ResultCode::TemporarilyUnavailable)) {
        return AppRegisterReply{requestId, code, {}};
    }

    return std::nullopt;
}

}  // namespace android::pushd