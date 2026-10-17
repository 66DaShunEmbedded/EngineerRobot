#pragma once

#include "dm_j4310_task.hpp"

namespace Modules
{

struct J4310DebugData
{
    uint32_t run_request = 0;

    float target_position_rad = 0.0f;
    float target_velocity_rad_s = 0.0f;

    float kp = 0.0f;
    float kd = 0.0f;
    float feedforward_torque_nm = 0.0f;

    uint32_t start_result = 0;
    uint32_t command_result = 0;

    uint32_t state = 0;
    uint32_t stop_reason = 0;
    uint32_t online = 0;

    float actual_position_rad = 0.0f;
    float actual_velocity_rad_s = 0.0f;
    float actual_torque_nm = 0.0f;

    uint32_t mos_temperature = 0;
    uint32_t motor_temperature = 0;
    uint32_t motor_status = 0;
};

extern volatile J4310DebugData j4310_debug;

void HandleJ4310Debug(
    DMJ4310Control &control,
    uint32_t now_ms);

void PublishJ4310Debug(const J4310Snapshot &snapshot);

}  // namespace Modules