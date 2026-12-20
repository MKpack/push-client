#define LOG_TAG "pushd"
#include <csignal>
#include <android-base/logging.h>
#include "PushDaemon.h"

int main(int, char** argv) {
    android::base::InitLogging(argv, android::base::LogdLogger(android::base::SYSTEM));

    signal(SIGPIPE, SIG_IGN);

    android::pushd::PushDaemon daemon;
    return daemon.run();
}