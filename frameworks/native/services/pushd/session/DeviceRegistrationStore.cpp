#include "DeviceRegistrationStore.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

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
}   // namespace

DeviceRegistrationStore::DeviceRegistrationStore(std::string markerPath) : mMarkerPath(std::move(markerPath)) {}


/**检查当前设备是否已经注册过 */
DeviceRegistrationStore::ReadState DeviceRegistrationStore::load(std::string_view deviceId) const {
    if (deviceId.empty())   return ReadState::UnRegistered;

    int fd;
    do {
        // 安全地打开文件：
        // 1. O_RDONLY: 只读模式
        // 2. O_CLOEXEC: 极其关键！防止 pushd 进程 fork 子进程时泄露这个文件描述符
        // do while 防止被中断打断
        fd = open(mMarkerPath.c_str(), O_RDONLY | O_CLOEXEC);
    } while(fd < 0 && errno == EINTR);

    // 文件打开失败的错误处理
    if (fd < 0) {
        // ENOENT表示文件不存在，如果文件不存在则表示未注册
        return errno == ENOENT ? ReadState::UnRegistered : ReadState::IoError;
    }

    // 申请读取缓冲区。
    // 为什么长度是 deviceId.size() + 2 ？
    // 1. +1 是为了容纳文件末尾可能存在的换行符 '\n'。
    // 2. 再 +1 是为了防范恶意篡改或数据残留。如果文件长度比预期还要长，多读出这一个字节，
    //    就能在最后证明 storedId 和 deviceId 长度不匹配，从而拦截克隆数据。
    std::string contents(deviceId.size() + 2, '\0');
    std::size_t size = 0;
    // 安全的全量读取，循环：防止中断导致的部分读取
    while (size < contents.size()) {
        const ssize_t count = read(fd, contents.data() + size, contents.size() - size);
        // 被系统信号中断，重试
        if (count < 0 && errno == EINTR) continue;  
        // IO错误，推出
        if (count < 0) {
            close(fd);
            return ReadState::IoError;
        }
        // 读到了末尾，正常退出
        if (count == 0) break;
        // 把大小从count加回size
        size += static_cast<std::size_t>(count);
    }
    close(fd);

    // 利用 string_view 的零拷贝特性，拿出有效部分的数据
    std::string_view storedId(contents.data(), size);
    // 剥离尾部\n换行符
    if (!storedId.empty() && storedId.back() == '\n') {
        storedId.remove_suffix(1);
    }
    // 防伪校验
    // TODO 后续应该要加随机生成算法
    return storedId == deviceId ? ReadState::Registered : ReadState::UnRegistered;
}

/**
 * 将当前设备的注册状态持久化到磁盘。
 * 采用“原子写（临时文件 + 重命名）”模式，保证在任何极端情况（如突然断电、进程被杀）下，
 * 注册文件要么完美写入，要么保持原样，绝对不会出现“写了一半的损坏状态”。
 */
bool DeviceRegistrationStore::markRegistered(std::string_view deviceId) const {
    if (deviceId.empty()) return false;

    std::string contents(deviceId);
    // 组装文件内容（追加 \n 换行符，符合 Linux 文本文件规范）
    contents.push_back('\n');
    // 准备临时文件模板。XXXXXX 是给 mkstemp 用的占位符。
    // 为什么不直接写目标文件？防止写入过程被打断，污染正式文件。
    std::string tempPath = mMarkerPath + ".XXXXXX";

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
    if (saved && closed && std::rename(tempPath.c_str(), mMarkerPath.c_str()) == 0) {
        return true;
    }

    // 上面操作如果有失败则把临时文件夹删掉
    unlink(tempPath.c_str());
    return false;
}

// 清除本地注册状态
bool DeviceRegistrationStore::clear() const {
    return unlink(mMarkerPath.c_str()) == 0 || errno == ENOENT;
}

}   // android::pushd