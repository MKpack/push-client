#pragma once

#include <cstdint>


namespace android::pushd::protocol {
// 协议帧的type
enum class FrameType: uint8_t {
    // 0x1x: 注册与会话
    DeviceRegister = 0x11,
    DeviceRegisterResult = 0x12,
    SessionOpen = 0x13,
    SessionReady = 0x14,
    SessionRejected = 0x15,

    // 0x2x: 心跳保活
    Heartbeat = 0x21,
    HeartbeatReply = 0x22,

    // 0x3x: 推送消息
    PushDeliver = 0x31,
    PushAck = 0x32,

    // 0x4x: 应用注册
    AppRegister = 0x41,
    AppRegisterResult = 0x42,
};
}   // android::pushd::protocol
