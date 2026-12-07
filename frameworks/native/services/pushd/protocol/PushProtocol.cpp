
#include "PushProtocol.h"

#include <algorithm>

namespace android::pushd::protocol {
namespace {

// [P, U, S, H, 1]
constexpr std::array<std::uint8_t, kHeaderSize - 1> kHeaderPrefix{
    static_cast<std::uint8_t>(kMagic >> 24),
    static_cast<std::uint8_t>(kMagic >> 16),
    static_cast<std::uint8_t>(kMagic >> 8),
    static_cast<std::uint8_t>(kMagic),
    kVersion,
};

std::optional<std::size_t> bodySizeFor(FrameType type) {
    switch (type) {
        case FrameType::SessionOpen:
        case FrameType::DeviceRegister:
            return kDeviceIdSize;
        case FrameType::DeviceRegisterResult:
            return kResultCodeSize;
        case FrameType::SessionReady:
            return 0;
        case FrameType::SessionRejected:
            return kResultCodeSize;
        default:
            return std::nullopt;
    }
}

}   // namespace

// check Header and decode header, return type
std::optional<FrameType> decodeHeader(const HeaderBytes &bytes) {
    // 检查MAGIC+VERSION
    if (!std::equal(kHeaderPrefix.begin(), kHeaderPrefix.end(), bytes.begin())) {
        return std::nullopt;
    }
    // 取出type并返回
    const auto type = static_cast<FrameType>(bytes.back());
    if (!bodySizeFor(type)) return std::nullopt;
    return type;
}

// check and decode frame
DecodeStatus decodeFrame(const std::uint8_t* bytes, std::size_t size, Frame& frame, std::size_t& consumed) {
    consumed = 0;
    // 如果不足header大小则直接不予理睬
    if (size < kHeaderSize) return DecodeStatus::NeedMoreData;

    // 把前kHeaderSize个字节拿出来交给decodeHeader检查
    HeaderBytes header{};
    std::copy_n(bytes, kHeaderSize, header.begin());
    const auto type = decodeHeader(header);
    if (!type) return DecodeStatus::InvaildHeader;

    // 检查body的长度是否已经齐全，如果不齐继续等待
    const std::size_t frameSize = kHeaderSize + *bodySizeFor(*type);
    if (size < frameSize) return DecodeStatus::NeedMoreData;

    // 拿数据，跳过kHeaderSize
    frame.body.assign(bytes + kHeaderSize, bytes + frameSize);
    frame.type = *type;
    consumed = frameSize;
    return DecodeStatus::Complete;
}

std::optional<std::vector<std::uint8_t>> encodeFrame(const Frame &frame) {
    const auto expectedSize = bodySizeFor(frame.type);
    if (!expectedSize || frame.body.size() != *expectedSize) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> bytes;
    // 提前申请一块足够大的连续内存，不然后期需要增加内存而不够就会造成性能消耗
    bytes.reserve(kHeaderSize + frame.body.size());
    // 把headerprefix数据插入到bytes的末尾
    bytes.insert(bytes.end(), kHeaderPrefix.begin(), kHeaderPrefix.end());
    // 然后把type追加到bytes末尾
    bytes.push_back(static_cast<std::uint8_t>(frame.type));
    // 最后把真正的数据加到末尾
    bytes.insert(bytes.end(), frame.body.begin(), frame.body.end());
    return bytes;
}
}   // namespace android::pushd::protocol