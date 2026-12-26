#pragma once

#include <optional>
#include <vector>
#include <array>
#include <cstddef>
#include <cstdint>
#include "FrameType.h"
#include "FrameCode.h"

// 协议帧的decode和encode设计
namespace android::pushd::protocol {
    inline constexpr std::uint32_t kMagic = 0x50555348; // ASCII "PUSH"
    inline constexpr std::uint8_t kVersion = 1;
    // PUSH + VERSION + TYPE = 6
    inline constexpr std::size_t kHeaderSize = 10; // PUSH(4) + VERSION(1) + TYPE(1) + LENGTH(4)
    inline constexpr std::size_t kMaxBodySize = 64 * 1024; // 64KB

    inline constexpr std::size_t kInstallUuidSize = 36;
    inline constexpr std::size_t kDeviceIdSize = 36;
    inline constexpr std::size_t kAppKeySize = 32;
    inline constexpr std::size_t kTokenSize = 32;
    inline constexpr std::size_t kRequestIdSize = 4;
    inline constexpr std::size_t kMsgIdSize = 8;
    inline constexpr std::size_t kPkgLenSize = 2;
    inline constexpr std::size_t kResultCodeSize = 2;



    using HeaderBytes = std::array<std::uint8_t, kHeaderSize>;

    struct Frame {
        FrameType type;
        std::vector<std::uint8_t> body;
    };

    struct DecodedHeader {
        FrameType type;
        std::uint32_t bodyLength;
    };

    enum class DecodeStatus {
        NeedMoreData,
        InvaildHeader,
        Complete
    };

    // 校验固定HEADER，取出type
    std::optional<DecodedHeader> decodeHeader(const HeaderBytes& bytes);

    // 拿出数据
    DecodeStatus decodeFrame(const std::uint8_t* bytes, std::size_t size, Frame& frame, std::size_t& consumed);

    // 校验长度，再编码成TCP字节
    std::optional<std::vector<std::uint8_t>> encodeFrame(const Frame& frame);

}   // namespace android::pushd::protocol