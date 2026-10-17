#include "dm_j4310_debug.hpp"

namespace Modules
{

volatile J4310DebugData j4310_debug{};

void HandleJ4310Debug(
    DMJ4310Control &control,
    uint32_t now_ms)
{
    static bool previous_run_request = false;

    const bool run_requested =
        j4310_debug.run_request != 0U;

    if (!run_requested)
    {
        if (previous_run_request)
        {
            control.stop();
        }

        previous_run_request = false;
        return;
    }

    DMJ4310Command command{};
    command.position_rad =
        j4310_debug.target_position_rad;
    command.velocity_rad_s =
        j4310_debug.target_velocity_rad_s;
    command.kp = j4310_debug.kp;
    command.kd = j4310_debug.kd;
    command.torque_nm =
        j4310_debug.feedforward_torque_nm;

    if (!previous_run_request)
    {
        previous_run_request = true;

        j4310_debug.start_result =
            control.start(command, now_ms) ? 1U : 2U;

        j4310_debug.command_result = 0U;
        return;
    }

    if (control.getState() == DMJ4310State::Running)
    {
        j4310_debug.command_result =
            control.setCommand(command) ? 1U : 2U;
    }
}

void PublishJ4310Debug(const J4310Snapshot &snapshot)
{
    j4310_debug.state =
        static_cast<uint32_t>(snapshot.state);

    j4310_debug.stop_reason =
        static_cast<uint32_t>(snapshot.stop_reason);

    j4310_debug.online =
        snapshot.online ? 1U : 0U;

    j4310_debug.actual_position_rad =
        snapshot.feedback.position_rad;

    j4310_debug.actual_velocity_rad_s =
        snapshot.feedback.velocity_rad_s;

    j4310_debug.actual_torque_nm =
        snapshot.feedback.torque_nm;

    j4310_debug.mos_temperature =
        snapshot.feedback.mos_temperature;

    j4310_debug.motor_temperature =
        snapshot.feedback.motor_temperature;

    j4310_debug.motor_status =
        snapshot.feedback.status_code;
}

}  // namespace Modules