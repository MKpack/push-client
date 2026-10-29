#define LOG_TAG "pushd"
#include <csignal>
#include <android-base/logging.h>
#include "PushDaemon.h"

static android::pushd::PushDaemon* gDaemon = nullptr;

static void onStopSignal(int ) {
    if (gDaemon != nullptr)
        gDaemon->requestStop();
}

int main(int , char** argv) {
    android::base::InitLogging(argv, android::base::LogdLogger(android::base::SYSTEM));

    signal(SIGPIPE, SIG_IGN);

    android::pushd::PushDaemon daemon;
    gDaemon = &daemon;

    struct sigaction sa = {};
    sa.sa_handler = onStopSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);

    return gDaemon->run();
}