#define LOG_TAG "pushd"
#include "PushDaemon.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>

#include <unistd.h>
#include <android-base/logging.h>

namespace android::pushd {

bool PushDaemon::connectToServer() {
    mFd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (mFd < 0) {
        PLOG(ERROR) << "socket failed";
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kServerPort);
    inet_pton(AF_INET, kServerIp, &addr.sin_addr);

    if (connect(mFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        PLOG(WARNING) << "connect " << kServerIp << ":" << kServerPort << " failed";
        closeConnection();
        return false; 
    }

    epoll_event ev{};
    ev.events = EPOLLIN | EPOLLRDHUP;
    ev.data.fd = mFd;
    epoll_ctl(mEpollFd, EPOLL_CTL_ADD, mFd, &ev);

    LOG(INFO) << "connected to " << kServerIp << ":" << kServerPort;
    return true;
}

void PushDaemon::closeConnection() {
    if (mFd >= 0) {
        epoll_ctl(mEpollFd, EPOLL_CTL_DEL, mFd, nullptr);
        close(mFd);
        mFd = -1;
    }
}

int PushDaemon::run() {
    LOG(INFO) << "pushd started, pid=" << getpid() << " uid=" << getuid();
    
    mEpollFd = epoll_create1(EPOLL_CLOEXEC);
    if (EPOLL_CLOEXEC < 0) {
        PLOG(ERROR) << "epoll_create1 failed";
        return 1;
    }

    // int tick = 0;
    while (mRunning.load()) {
        // LOG(INFO) << "alive, tick" << tick++;

        if (mFd < 0 && !connectToServer()) {
            sleep(kReconnectSec);
            continue;
        }
        epoll_event events[4];
        int n = epoll_wait(mEpollFd, events, 4, kHeartbeatMs);
        
        if (n < 0) {
            if (errno == EINTR) continue;
            PLOG(ERROR) << "epoll wait failed";
            break;
        }

        if (n == 0) {
            const char ping[] = "PING\n";
            if (send(mFd, ping, sizeof(ping) - 1, MSG_NOSIGNAL) < 0) {
                PLOG(WARNING) << "send heartbeat failed";
                closeConnection();
            }
            continue;
        }

        for (int i = 0; i < n; i++) {
            if (events[i].events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
                LOG(INFO) << "connection closed";
                closeConnection();
                break;
            }
            if (events[i].events & EPOLLIN) {
                char buf[1024];
                ssize_t len = recv(mFd, buf, sizeof(buf), 0);
                if (len <= 0) {
                    LOG(INFO) << "connection closed";
                    closeConnection();
                    break;
                }
                LOG(INFO) << "recv: " << std::string(buf, len);
            }
        }

        // // TODO: 后续替换为 EventLoop（epoll）+ 长连接
        // // 按秒睡眠，收到停止请求后最多 1 秒内就能退出
        // for (int i = 0; i < kTickSeconds && mRunning.load(); ++i) {
        //     sleep(1);
        // }
    }
    closeConnection();
    close(mEpollFd);
    LOG(INFO) << "pushd stopping";
    return 0;
}

void PushDaemon::requestStop() {
    mRunning.store(false);
}
}   // namespace android::pushd