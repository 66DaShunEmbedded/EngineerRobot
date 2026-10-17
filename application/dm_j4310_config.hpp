#pragma once

#include "dm_j4310_task.hpp"

namespace Modules
{


inline constexpr bool kJ4310CommunicationConfigured = false;

inline constexpr J4310TaskConfig kJ4310TaskConfig = []
{
    J4310TaskConfig config{};

    config.motor.motor_id = 0;
    config.motor.feedback_id = 0;

    config.motor.position_max = 0.0f;
    config.motor.velocity_max = 0.0f;
    config.motor.torque_max = 0.0f;

    config.motor.timeout_ms = 100;
    config.startup_timeout_ms = 300;
    config.period_ms = 2;

    config.enabled_status_code = 0xFFU;

    return config;
}();

}  // namespace Modules