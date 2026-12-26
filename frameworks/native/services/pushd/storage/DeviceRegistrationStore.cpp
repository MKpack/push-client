#include "DeviceRegistrationStore.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include <utility>
#include <array>
#include <cctype>
#include <cstdint>

#include "../protocol/PushProtocol.h"

namespace android::pushd {
namespace {

// 全量安全写入，确保bytes中的所有数据完整、安全的写入文件描述符fd中（一般会先写入内存，而不一定会直接落到硬存中）
bool writeAll(int fd, std::string_view bytes) {
    while (!bytes.empty()) {
        // 尝试写入当前剩余的所有数据，count为本次真实写入的字节数
        const ssize_t count = write(fd, bytes.data(), bytes.size());
        // linux中可能不会一次性帮你写入，可能会有中断什么的打断你的写入
        if (count < 0 && errno == EINTR) continue;
        // 发生了IO错误，如磁盘满了
        if (count <= 0) return false;
        // 将string_view的观察窗口向后滑动count个字节，下一圈循环只写入还没写的（bytes前面已经写完的数据其实没删除只是观察窗口后移了）
        bytes.remove_prefix(static_cast<std::size_t>(count));
    }
    return true;
}

bool isValidUuid(std::string_view value) {
    if (value.size() != protocol::kDeviceIdSize) return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char ch = value[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (ch != '-')  return false;
        } else {
            // 判断是否为16进制字符
            if (!std::isxdigit(static_cast<unsigned char>(ch))) return false;
        }
    }
    return true;
}

// 通过文件路径读文件，拿到对应的uuid
bool readUuidFile(const std::string& path, std::string& outValue, bool& outNotFound) {
    outNotFound = false;
    int fd;
    do {
        // 安全地打开文件：
        // 1. O_RDONLY: 只读模式
        // 2. O_CLOEXEC: 极其关键！防止 pushd 进程 fork 子进程时泄露这个文件描述符
        // do while 防止被中断打断
        fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        // ENOENT 表示文件不存在
        if (errno == ENOENT) {
            outNotFound = true;
            return true;
        }
        return false;
    }

    // 申请读取缓冲区。
    // 为什么长度是 deviceId.size() + 2 ？
    // 1. +1 是为了容纳文件末尾可能存在的换行符 '\n'。
    // 2. 再 +1 是为了防范恶意篡改或数据残留。如果文件长度比预期还要长，多读出这一个字节，
    //    就能在最后证明 storedId 和 deviceId 长度不匹配，从而拦截克隆数据。
    std::string contents(protocol::kDeviceIdSize + 2, '\0');
    std::size_t size = 0;
    // 安全的全量读取，循环：防止中断导致的部分读取
    while (size < contents.size()) {
        const ssize_t count = read(fd, contents.data() + size, contents.size() - size);
        // 被系统信号中断，重试
        if (count < 0 && errno == EINTR) continue;
        // IO错误退出
        if (count < 0) {
            close(fd);
            return false;
        }
        if (count == 0) break;
        size += static_cast<std::size_t>(count);
    }
    close(fd);

    // 利用 string_view 的零拷贝特性，拿出有效部分的数据
    std::string_view stored(contents.data(), size);
    // 把\n移除
    if (!stored.empty() && stored.back() == '\n') {
        stored.remove_suffix(1);
    }
    if (!isValidUuid(stored)) {
        outNotFound = true;
        return true;
    }

    outValue.assign(stored);
    return true;
}

/**
 * 将当前设备的注册状态持久化到磁盘。
 * 采用“原子写（临时文件 + 重命名）”模式，保证在任何极端情况（如突然断电、进程被杀）下，
 * 注册文件要么完美写入，要么保持原样，绝对不会出现“写了一半的损坏状态”。
 */
bool writeUuidFileAtomic(const std::string& path, std::string_view value) {
    if (!isValidUuid(value)) return false;

    std::string contents(value);
    // 组装文件内容（追加 \n 换行符，符合 Linux 文本文件规范）
    contents.push_back('\n');
    
    // 准备临时文件模板。XXXXXX 是给 mkstemp 用的占位符。
    // 为什么不直接写目标文件？防止写入过程被打断，污染正式文件。
    std::string tempPath = path + ".XXXXXX";

    // mkstemp 会在底层把 XXXXXX 替换成随机字符，并以独占模式（O_CREAT | O_EXCL）安全打开。
    // 哪怕多个 pushd 线程同时执行这行代码，系统也会保证它们生成不同的临时文件，互不干扰。
    const int fd = mkstemp(tempPath.data());
    if (fd < 0) return false;

    // 写入并强制落盘
    // writeAll让他写入内存
    // fsync强迫操作系统立即把数据写入物理闪存中
    const bool saved = writeAll(fd, contents) && fsync(fd) == 0;
    const bool closed = close(fd) == 0;

    // std::rename 在 POSIX 系统底层是一个“原子操作”。
    // 它在一瞬间把完整的临时文件重命名为正式的 markerPath，并覆盖旧文件。
    if (saved && closed && std::rename(tempPath.c_str(), path.c_str()) == 0) {
        return true;
    }

    // 上面操作如果有失败则把临时文件夹删掉
    unlink(tempPath.c_str());
    return false;
}

bool generateUuidV4(std::string& outUuid) {
    int fd;
    do {
        fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return false;

    // 固定16字节的容量
    std::array<std::uint8_t, 16> bytes{};
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const ssize_t count = read(fd, bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            close(fd);
            return false;
        }
        offset += static_cast<std::size_t>(count);
    }
    close(fd);

    // RFC 4122 version 4 & variant
    // 0x0F: 0000 1111 清空高4位，0x40: 0100 0000 高四位强制写成 0100，表示版本4 
    // 0x3F: 0011 1111 0x80: 1000 0000 高两位强制写成 10，表示范围为 8-b
    bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0F) | 0x40);
    bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3F) | 0x80);

    char formatted[37];

    // exmaple：d18f75d5-a1ab-49d0-957e-bfe7077c3073
    // %02x 以两位十六进制输出，不足两位前面补0，小写
    // 一个字节对应两位十六进制数
    const int written = std::snprintf(
            formatted, sizeof(formatted),
            "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
            bytes[0], bytes[1], bytes[2], bytes[3],
            bytes[4], bytes[5],
            bytes[6], bytes[7],
            bytes[8], bytes[9],
            bytes[10], bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]);
    if (written != 36) return false;

    outUuid.assign(formatted, 36);
    return true;
}
}   // namespace

DeviceRegistrationStore::DeviceRegistrationStore(
    std::string installUuidPath,
    std::string deviceIdPath)
    : mInstallUuidPath(std::move(installUuidPath)),
      mDeviceIdPath(std::move(deviceIdPath)) {}

// 加载或创建 install_uuid
bool DeviceRegistrationStore::loadOrCreateInstallUuid(std::string& outInstallUuid) const {
    bool notFound = false;
    if (!readUuidFile(mInstallUuidPath, outInstallUuid, notFound)) {
        return false;
    }
    if (!notFound) {
        return true;
    }
    // 没读到，生成全新的 install_uuid并落盘
    std::string generated;
    if (!generateUuidV4(generated) || !writeUuidFileAtomic(mInstallUuidPath, generated)) {
        return false;
    }
    outInstallUuid = std::move(generated);
    return true;
}

DeviceRegistrationStore::ReadState DeviceRegistrationStore::loadDeviceId(std::string& outDeviceId) const {
    bool notFound = false;
    if (!readUuidFile(mDeviceIdPath, outDeviceId, notFound)) {
        return ReadState::IoError;
    }
    return notFound ? ReadState::UnRegistered : ReadState::Registered;
}

bool DeviceRegistrationStore::saveDeviceId(std::string_view deviceId) const {
    return writeUuidFileAtomic(mDeviceIdPath, deviceId);
}

bool DeviceRegistrationStore::clearDeviceId() const {
    return unlink(mDeviceIdPath.c_str()) == 0 || errno == ENOENT;
}
}   // android::pushd