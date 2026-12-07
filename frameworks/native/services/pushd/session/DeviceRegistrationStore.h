#pragma once

#include <string>
#include <string_view>

/**
 * 注册状态管理中心
 */
namespace android::pushd {
// 禁止继承
class DeviceRegistrationStore final {
public:
    enum class ReadState {
        Registered,
        UnRegistered,
        IoError,
    };

    explicit DeviceRegistrationStore(std::string markerPath = "/data/misc/pushd/registered");

    [[nodiscard]] ReadState load(std::string_view deviceId) const;      // 只读不写
    [[nodiscard]] bool markRegistered(std::string_view deviceId) const;
    [[nodiscard]] bool clear() const;

private:
    std::string mMarkerPath;
};


}   // namespace android::pushd