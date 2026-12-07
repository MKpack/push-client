#pragma once

#include <cstdint>


namespace android::pushd::protocol {
// 协议帧的type
enum class FrameType: uint8_t {
    SessionOpen = 0x01,
    SessionReady = 0x02,
    DeviceRegister = 0x05,
    DeviceRegisterResult = 0x06,
    SessionRejected = 0x07
};
}   // android::pushd::protocol
