#define LOG_TAG "pushd"

#include "PushDaemon.h"

#include <cerrno>
#include <csignal>
#include <ctime>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <android-base/logging.h>

namespace android::pushd {

int PushDaemon::run() {
    if (!initEventLoop()) {
        shutdownEventLoop();
        return 1;
    }

    int exitCode = 0;
    bool stopping = false;
    mReconnectAt = Clock::now();

    while (!stopping) {
        // 进行首次连接或重连
        if (mConnection.fd() < 0 && mReconnectAt && Clock::now() >= *mReconnectAt) {
            mReconnectAt.reset();
            if (!connectAndStart()) {
                scheduleReconnect();
            }
        }

        rearmTimer();

        epoll_event events[4]{};
        const int count = epoll_wait(mEpollFd, events, 4, -1);
        if (count < 0) {
            if (errno == EINTR) continue;
            PLOG(ERROR) << "epoll_wait failed";
            exitCode = 1;
            break;
        }

        bool timerFired = false;
        bool socketEvent = false;
        std::uint32_t socketFlags = 0;

        // 处理epoll events列表，不同的事情有不同的处理逻辑
        for (int i = 0; i < count; ++i) {
            const int fd = events[i].data.fd;
            if (fd == mSignalFd) {
                drainSignalFd();
                stopping = true;
            } else if (fd == mTimerFd) {
                drainTimerFd();
                timerFired = true;
            } else if (fd == mConnection.fd()) {
                socketEvent = true;
                socketFlags = events[i].events;
            }
        }

        if (stopping) break;

        // 同一批事件里先处理 socket 再处理 timer，避免回包和超时同时到达时误判超时
        if (socketEvent) {
            if (!drainFrames() || (socketFlags & (EPOLLERR | EPOLLHUP | EPOLLRDHUP))) {
                scheduleReconnect();
                continue;
            }
        }

        if (timerFired && mConnection.fd() >= 0) {
            if (!mController.onTimer(Clock::now())) {
                scheduleReconnect();
            }
        }
    }

    shutdownEventLoop();
    return exitCode;
}

bool PushDaemon::initEventLoop() {
    // 创建epoll内核实例
    mEpollFd = epoll_create1(EPOLL_CLOEXEC);
    if (mEpollFd < 0) {
        PLOG(ERROR) << "epoll_create1 failed";
        return false;
    }

    // SIGTERM（系统 stop pushd 或关机时发来）和 SIGINT（Ctrl+C）默认会直接强杀进程
    // 必须先屏蔽 SIGTERM/SIGINT，signalfd 才能接管，这样信号到来时就会变成mSignalFd可读事件，pushd可以优雅退出
    // sigset_t 是一个集合类型，sigemptyset先清空集合，sigaddset再把SIGTERM/SIGINT加入集合
    // SIG_BLOCK告诉内核，把mask里的这两个信号屏蔽掉，别按默认方式处理，然后转由mSignalFd接管
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    if (sigprocmask(SIG_BLOCK, &mask, nullptr) < 0) {
        PLOG(ERROR) << "sigprocmask failed";
        return false;
    }

    mSignalFd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (mSignalFd < 0) {
        PLOG(ERROR) << "signalfd failed";
        return false;
    }

    mTimerFd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (mTimerFd < 0) {
        PLOG(ERROR) << "timerfd_create failed";
        return false;
    }

    return addToEpoll(mSignalFd, EPOLLIN) && addToEpoll(mTimerFd, EPOLLIN);
}

void PushDaemon::shutdownEventLoop() {
    closeConnection();
    if (mTimerFd >= 0) {
        ::close(mTimerFd);
        mTimerFd = -1;
    }
    if (mSignalFd >= 0) {
        ::close(mSignalFd);
        mSignalFd = -1;
    }
    if (mEpollFd >= 0) {
        ::close(mEpollFd);
        mEpollFd = -1;
    }
}

bool PushDaemon::addToEpoll(int fd, std::uint32_t events) {
    epoll_event event{};
    event.events = events;
    event.data.fd = fd;
    if (epoll_ctl(mEpollFd, EPOLL_CTL_ADD, fd, &event) < 0) {
        PLOG(ERROR) << "epoll_ctl add failed for fd=" << fd;
        return false;
    }
    return true;
}

bool PushDaemon::connectAndStart() {
    // 连接前做一些本地的准备工作
    if (!mController.prepareBeforeConnect()) {
        return false;
    }

    // 正式连接
    if (!mConnection.connectTo(kServerIp, kServerPort)) {
        LOG(WARNING) << "failed to connect to " << kServerIp << ':' << kServerPort;
        return false;
    }

    // 把socket连接add到epoll中去监听
    if (!addToEpoll(mConnection.fd(), EPOLLIN | EPOLLRDHUP)) {
        return false;
    }

    // 连接成功，告诉SessionController，他会去更新一些状态，并发请求
    return mController.onConnected(Clock::now());
}

void PushDaemon::closeConnection() {
    if (mConnection.fd() >= 0 && mEpollFd >= 0) {
        epoll_ctl(mEpollFd, EPOLL_CTL_DEL, mConnection.fd(), nullptr);
    }
    mConnection.close();
    mController.onDisconnected();
}

void PushDaemon::scheduleReconnect() {
    closeConnection();
    mReconnectAt = Clock::now() + kReconnectDelay;
}

void PushDaemon::rearmTimer() {
    const auto target =
            mConnection.fd() < 0 ? mReconnectAt : mController.nextDeadline();

    itimerspec spec{};
    if (target) {
        const auto now = Clock::now();
        const auto diffNs =
                std::chrono::duration_cast<std::chrono::nanoseconds>(*target - now).count();
        if (diffNs <= 0) {
            // it_value 全 0 表示取消定时器，已到期时设 1ns 让 epoll 立即触发
            spec.it_value.tv_nsec = 1;
        } else {
            spec.it_value.tv_sec = static_cast<time_t>(diffNs / 1'000'000'000LL);
            spec.it_value.tv_nsec = static_cast<long>(diffNs % 1'000'000'000LL);
        }
    }

    if (timerfd_settime(mTimerFd, 0, &spec, nullptr) < 0) {
        PLOG(ERROR) << "timerfd_settime failed";
    }
}

bool PushDaemon::drainFrames() {
    using Status = PushConnection::ReceiveStatus;

    protocol::Frame frame{};
    while (true) {
        switch (mConnection.receiveFrame(frame)) {
            case Status::FrameReady:
                if (!mController.onFrame(frame, Clock::now())) return false;
                break;
            case Status::WouldBlock:
                return true;
            case Status::PeerClosed:
                LOG(INFO) << "push server closed the connection";
                return false;
            case Status::InvalidFrame:
                LOG(WARNING) << "invalid or incomplete frame from push server";
                return false;
            case Status::IoError:
                PLOG(WARNING) << "failed to read push connection";
                return false;
        }
    }
}

void PushDaemon::drainTimerFd() {
    std::uint64_t expirations = 0;
    while (true) {
        const ssize_t n = ::read(mTimerFd, &expirations, sizeof(expirations));
        if (n < 0 && errno == EINTR) continue;
        break;
    }
}

void PushDaemon::drainSignalFd() {
    signalfd_siginfo info{};
    while (true) {
        const ssize_t n = ::read(mSignalFd, &info, sizeof(info));
        if (n < 0 && errno == EINTR) continue;
        if (n == static_cast<ssize_t>(sizeof(info))) {
            LOG(INFO) << "received signal " << info.ssi_signo << ", stopping pushd";
        }
        break;
    }
}

}  // namespace android::pushd