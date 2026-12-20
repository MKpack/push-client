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

    explicit DeviceRegistrationStore(
        std::string installUuidPath = "/data/misc/pushd/install_uuid",
        std::string deviceIdPath = "/data/misc/pushd/device_id");
    
    // 读取本地install_uuid: 若不存在则随机生成并同步落盘
    [[nodiscard]] bool loadOrCreateInstallUuid(std::string& outInstallUuid) const;

    // 读取服务端签发的 device_id
    [[nodiscard]] ReadState loadDeviceId(std::string& outDeviceId) const;      // 只读不写
    [[nodiscard]] bool saveDeviceId(std::string_view deviceId) const;
    [[nodiscard]] bool clearDeviceId() const;

private:
    std::string mInstallUuidPath;
    std::string mDeviceIdPath;
};


}   // namespace android::pushd