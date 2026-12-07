#pragma once

#include <cstdint>

// result
namespace android::pushd {
enum class ResultCode : std::uint16_t {
        Ok = 0,
        DeviceNotRegistered = 1001,
        TemporarilyUnavailable = 2001,
};
}

