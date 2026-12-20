#pragma once

namespace android::pushd {

// 维护pushd中设备的生命周期和连接状态
class DeviceSession final {
public:
    enum class State {
        Idle,                       // 空闲
        WaitingForRegisterResult,   // 已发起注册请求，正在等待注册结果返回
        WaitingForSessionResult,    // 已发起打开会话请求，正在等待会话建立结果
        Online,                     // 设备已上线
    };

    // 获取当前会话状态
    [[nodiscard]] State state() const { return mState; }

    // 检查是否已经尝试过注册
    [[nodiscard]] bool registrationAttempted() const {
        return mRegistrationAttempted;
    }

    // 开始设备注册流程
    [[nodiscard]] bool beginRegistration() {
        if (mRegistrationAttempted ||
            !transition(State::Idle, State::WaitingForRegisterResult)) {
            return false;
        }

        mRegistrationAttempted = true;
        return true;
    }

    // 注册成功并直接上线
    [[nodiscard]] bool completeRegistrationAndMarkOnline() {
        return transition(State::WaitingForRegisterResult, State::Online);
    }

    // 开始设备上线流程
    [[nodiscard]] bool beginSessionOpen() {
        return transition(State::Idle, State::WaitingForSessionResult);
    }

    // 设备上线
    [[nodiscard]] bool markOnline() {
        return transition(State::WaitingForSessionResult, State::Online);
    }

    // 设备上线被拒绝
    [[nodiscard]] bool rejectSessionOpen() {
        return transition(State::WaitingForSessionResult, State::Idle);
    }

private:
    bool transition(State expected, State next) {
        if (mState != expected) return false;

        mState = next;
        return true;
    }

    State mState = State::Idle;
    bool mRegistrationAttempted = false;
};

}  // namespace android::pushd