
#include "PushProtocol.h"

#include <algorithm>

namespace android::pushd::protocol {
namespace {

// [P, U, S, H, 1]
constexpr std::array<std::uint8_t, 5> kHeaderPrefix{
    static_cast<std::uint8_t>(kMagic >> 24),
    static_cast<std::uint8_t>(kMagic >> 16),
    static_cast<std::uint8_t>(kMagic >> 8),
    static_cast<std::uint8_t>(kMagic),
    kVersion,
};

// 检查type是否合法
bool isValidFrameType(FrameType type) {
    switch (type) {
        case FrameType::SessionOpen:
        case FrameType::SessionReady:
        case FrameType::DeviceRegister:
        case FrameType::DeviceRegisterResult:
        case FrameType::SessionRejected:
        case FrameType::Heartbeat:
        case FrameType::HeartbeatReply:
        case FrameType::PushDeliver:
        case FrameType::PushAck:
        case FrameType::AppRegister:
        case FrameType::AppRegisterResult:
            return true;
        default:
            return false;
    }
}
}   // namespace

// check Header and decode header, return decoded type and body length
std::optional<DecodedHeader> decodeHeader(const HeaderBytes &bytes) {
    // 检查MAGIC+VERSION
    if (!std::equal(kHeaderPrefix.begin(), kHeaderPrefix.end(), bytes.begin())) {
        return std::nullopt;
    }
    // 取出type并返回（拿到第6个字节）
    const auto type = static_cast<FrameType>(bytes[5]);
    if (!isValidFrameType(type)) return std::nullopt;
    const std::uint32_t bodyLength =
        (static_cast<std::uint32_t>(bytes[6]) << 24) |
        (static_cast<std::uint32_t>(bytes[7]) << 16) |
        (static_cast<std::uint32_t>(bytes[8]) << 8) |            
        static_cast<std::uint32_t>(bytes[9]);
    if (bodyLength > kMaxBodySize) return std::nullopt;

    return DecodedHeader{type, bodyLength};
}

// check and decode frame
DecodeStatus decodeFrame(const std::uint8_t* bytes, std::size_t size, Frame& frame, std::size_t& consumed) {
    consumed = 0;
    // 如果不足header大小则直接不予理睬
    if (size < kHeaderSize) return DecodeStatus::NeedMoreData;

    // 把前kHeaderSize个字节拿出来交给decodeHeader检查
    HeaderBytes header{};
    std::copy_n(bytes, kHeaderSize, header.begin());
    const auto decoded = decodeHeader(header);
    if (!decoded) return DecodeStatus::InvaildHeader;

    // 检查body的长度是否已经齐全，如果不齐继续等待
    const std::size_t frameSize = kHeaderSize + decoded->bodyLength;
    if (size < frameSize) return DecodeStatus::NeedMoreData;

    // 拿数据，跳过kHeaderSize
    frame.body.assign(bytes + kHeaderSize, bytes + frameSize);
    frame.type = decoded->type;
    consumed = frameSize;
    return DecodeStatus::Complete;
}

std::optional<std::vector<std::uint8_t>> encodeFrame(const Frame &frame) {
    if (!isValidFrameType(frame.type) || frame.body.size() > kMaxBodySize) {
        return std::nullopt;
    }
    const auto bodyLength = static_cast<std::uint32_t>(frame.body.size());
    std::vector<std::uint8_t> bytes;
    // 提前申请一块足够大的连续内存，不然后期需要增加内存而不够就会造成性能消耗
    bytes.reserve(kHeaderSize + frame.body.size());
    // 把headerprefix数据插入到bytes的末尾
    bytes.insert(bytes.end(), kHeaderPrefix.begin(), kHeaderPrefix.end());
    // 然后把type追加到bytes末尾
    bytes.push_back(static_cast<std::uint8_t>(frame.type));
    // 把LENGTH加上
    bytes.push_back(static_cast<std::uint8_t>(bodyLength >> 24));
    bytes.push_back(static_cast<std::uint8_t>(bodyLength >> 16));
    bytes.push_back(static_cast<std::uint8_t>(bodyLength >> 8));
    bytes.push_back(static_cast<std::uint8_t>(bodyLength));
    // 最后把真正的数据加到末尾
    bytes.insert(bytes.end(), frame.body.begin(), frame.body.end());
    return bytes;
}
}   // namespace android::pushd::protocol