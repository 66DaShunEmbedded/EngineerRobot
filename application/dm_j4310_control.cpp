#include "dm_j4310_control.hpp"
#include <cmath>

namespace Modules
{

DMJ4310Control::DMJ4310Control(
    DMJ4310 &motor,
    uint32_t startup_timeout_ms,
    uint8_t enabled_status_code)
    : motor_(motor),
      startup_timeout_ms_(startup_timeout_ms),
      enabled_status_code_(enabled_status_code)
{
}

DMJ4310State DMJ4310Control::getState() const
{
    return state_;
}

DMJ4310StopReason DMJ4310Control::getStopReason() const
{
    return stop_reason_;
}
void DMJ4310Control::stop()
{
    state_ = DMJ4310State::Disabled;
    stop_reason_ = DMJ4310StopReason::None;

    command_ = DMJ4310Command{};

    motor_.disable();
}

void DMJ4310Control::trip(DMJ4310StopReason reason)
{
    state_ = DMJ4310State::Tripped;
    stop_reason_ = reason;

    command_ = DMJ4310Command{};

    motor_.disable();
}

bool DMJ4310Control::isCommandValid(
    const DMJ4310Command &command) const
{
    const DMJ4310Config config = motor_.getConfig();

    if (!std::isfinite(config.position_max) ||
        !std::isfinite(config.velocity_max) ||
        !std::isfinite(config.torque_max) ||
        config.position_max <= 0.0f ||
        config.velocity_max <= 0.0f ||
        config.torque_max <= 0.0f)
    {
        return false;
    }

    if (!std::isfinite(command.position_rad) ||
        !std::isfinite(command.velocity_rad_s) ||
        !std::isfinite(command.kp) ||
        !std::isfinite(command.kd) ||
        !std::isfinite(command.torque_nm))
    {
        return false;
    }

    if (std::fabs(command.position_rad) > config.position_max ||
        std::fabs(command.velocity_rad_s) > config.velocity_max ||
        std::fabs(command.torque_nm) > config.torque_max ||
        command.kp < 0.0f || command.kp > 500.0f ||
        command.kd < 0.0f || command.kd > 5.0f)
    {
        return false;
    }

    if (command.kp > 0.0f && command.kd <= 0.0f)
    {
        return false;
    }

    return true;
}

bool DMJ4310Control::setCommand(
    const DMJ4310Command &command)
{
    if (state_ != DMJ4310State::Running)
    {
        return false;
    }

    if (!isCommandValid(command))
    {
        trip(DMJ4310StopReason::InvalidCommand);
        return false;
    }

    command_ = command;
    return true;
}

bool DMJ4310Control::start(
    const DMJ4310Command &command,
    uint32_t now_ms)
{
    
    if (enabled_status_code_ > 0x07U)
    {
        return false;
    }

    if (state_ != DMJ4310State::Disabled)
    {
        return false;
    }

    const DMJ4310Config config = motor_.getConfig();

    if (config.motor_id > 0x7FFU ||
        config.feedback_id > 0x7FFU ||
        config.timeout_ms == 0U ||
        startup_timeout_ms_ == 0U)
    {
        return false;
    }

    if (!isCommandValid(command))
    {
        trip(DMJ4310StopReason::InvalidCommand);
        return false;
    }

    if (!motor_.isOnline(now_ms))
    {
        trip(DMJ4310StopReason::FeedbackTimeout);
        return false;
    }

    if (motor_.hasFault())
    {
        trip(DMJ4310StopReason::MotorFault);
        return false;
    }

    command_ = command;
    start_ms_ = now_ms;
    stop_reason_ = DMJ4310StopReason::None;
    state_ = DMJ4310State::Starting;

    if (!motor_.enable())
    {
        trip(DMJ4310StopReason::SendFailed);
        return false;
    }

    return true;
}

void DMJ4310Control::update(uint32_t now_ms)
{
    if (state_ == DMJ4310State::Disabled ||
        state_ == DMJ4310State::Tripped)
    {
        motor_.disable();
        return;
    }

    if (motor_.hasFault())
    {
        trip(DMJ4310StopReason::MotorFault);
        return;
    }

    const DMJ4310Feedback feedback = motor_.getFeedback();

    if (state_ == DMJ4310State::Starting)
    {
        const uint32_t elapsed_ms = now_ms - start_ms_;

        if (elapsed_ms >= startup_timeout_ms_)
        {
            trip(DMJ4310StopReason::FeedbackTimeout);
            return;
        }

        const bool newer_feedback =
            feedback.received &&
            static_cast<uint32_t>(now_ms - feedback.last_rx_ms)
                < elapsed_ms;

        if (newer_feedback &&
            motor_.isOnline(now_ms) &&
            feedback.status_code == enabled_status_code_)
        {
            state_ = DMJ4310State::Running;
            return;
        }

        if (!motor_.sendMIT(0.0f, 0.0f, 0.0f, 0.0f, 0.0f))
        {
            trip(DMJ4310StopReason::SendFailed);
        }

        return;
    }

    if (state_ == DMJ4310State::Running)
    {
        if (!motor_.isOnline(now_ms))
        {
            trip(DMJ4310StopReason::FeedbackTimeout);
            return;
        }

        if (feedback.status_code != enabled_status_code_)
        {
            trip(DMJ4310StopReason::UnexpectedDisabled);
            return;
        }

        if (!isCommandValid(command_))
        {
            trip(DMJ4310StopReason::InvalidCommand);
            return;
        }

        if (!motor_.sendMIT(
                command_.position_rad,
                command_.velocity_rad_s,
                command_.kp,
                command_.kd,
                command_.torque_nm))
        {
            trip(DMJ4310StopReason::SendFailed);
        }
    }
}

}  // namespace Modules