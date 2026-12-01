#pragma once


#include <array>
#include <string>

#include "result.hpp"

namespace ff {

enum class DeviceState : std::uint8_t {
    Disconnected = 0,
    Idle,
    Acquiring,
    Processing,
    Error,
    Recovering,
    Stopping
};

enum class DeviceEvent : std::uint8_t {
    Connect = 0,
    Disconnect,
    StartAcquire,
    StopAcquire,
    EnterProcessing,
    FinishProcessing,
    Fail,
    BeginRecover,
    RecoverDone,
    RequestStop
};

[[nodiscard]] inline const char* ToString(const DeviceState& s) noexcept {
    constexpr std::array<const char*, 7> names = {
        "Disconnected", "Idle", "Acquiring", "Processing", "Error", "Recovering", "Stopping"};
    return names[static_cast<std::size_t>(s)];
}

[[nodiscard]] inline const char* ToString(const DeviceEvent& e) noexcept {
    constexpr std::array<const char*, 10> names = {
        "Connect", "Disconnect", "StartAcquire", "StopAcquire", "EnterProcessing",
        "FinishProcessing", "Fail", "BeginRecover", "RecoverDone", "RequestStop"};
    return names[static_cast<std::size_t>(e)];
}

[[nodiscard]] constexpr bool CanTransition(DeviceState from, DeviceEvent e) noexcept {
    using S = DeviceState; using E = DeviceEvent;
    switch (from) {
    case S::Disconnected: return e == E::Connect;
    case S::Idle:         return e == E::Disconnect || e == E::StartAcquire ||
                                 e == E::Fail;
    case S::Acquiring:    return e == E::RequestStop || e == E::StopAcquire || e == E::EnterProcessing ||
                                 e == E::Fail || e == E::Disconnect;
    case S::Processing:   return e == E::FinishProcessing || e == E::Fail ||
                                 e == E::StopAcquire;
    case S::Error:        return e == E::BeginRecover || e == E::Disconnect;
    case S::Recovering:   return e == E::RecoverDone || e == E::Fail ||
                                 e == E::Disconnect;
    case S::Stopping:     return e == E::StopAcquire || e == E::Fail;
    }
    return false;
}

class StateMachine {
public:
    [[nodiscard]] DeviceState State() const noexcept {
        return state_;
    }
    [[nodiscard]] bool Can(const DeviceEvent& e) const noexcept {
        return CanTransition(state_, e);
    }
    Status Apply(const DeviceEvent& e) {
        if (!CanTransition(state_, e)) {
            return Status::Failure(MakeError(
                ErrorCode::InvalidArgument,
                std::string("cannot handle ") + ToString(e) +
                " while " + ToString(state_),
                "DeviceStateMachine::apply"));
        }
        switch (e) {
        case DeviceEvent::Connect:          state_ = DeviceState::Idle;        break;
        case DeviceEvent::Disconnect:       state_ = DeviceState::Disconnected;break;
        case DeviceEvent::StartAcquire:     state_ = DeviceState::Acquiring;   break;
        case DeviceEvent::StopAcquire:      state_ = DeviceState::Idle;        break;
        case DeviceEvent::EnterProcessing:  state_ = DeviceState::Processing;  break;
        case DeviceEvent::FinishProcessing: state_ = DeviceState::Idle;        break;
        case DeviceEvent::Fail:             state_ = DeviceState::Error;       break;
        case DeviceEvent::BeginRecover:     state_ = DeviceState::Recovering;  break;
        case DeviceEvent::RecoverDone:      state_ = DeviceState::Idle;        break;
        case DeviceEvent::RequestStop:      state_ = DeviceState::Stopping;    break;
        }
        return OK();
    }
private:
    DeviceState state_ = DeviceState::Disconnected;
};

} // namespace ff
