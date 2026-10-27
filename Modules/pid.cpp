#include "pid.hpp"

namespace PID
{

float Pid::Update(float target, float measurement)
{
    if (config.dt <= 0.0f)
    {
        return 0.0f;
    }

    state.target      = target;
    state.measurement = measurement;

    state.error = target - measurement;

    state.p_output = config.kp * state.error;
    state.d_output = config.kd * (state.last_measurement - measurement) / config.dt;
    state.integral += config.ki * state.error * config.dt;
    state.integral = Clamp(state.integral, config.integral_limit);  // 夹积分

    state.last_measurement = state.measurement;

    state.i_output = state.integral;
    state.output   = state.p_output + state.d_output + state.i_output;
    state.output   = Clamp(state.output, config.output_limit);  // 夹输出
    return state.output;
}

void Pid::Reset() { state = State{}; }

float Pid::Clamp(float value, float limit)
{
    if (value >= limit)
        return limit;
    else if (value <= -limit)
        return -limit;
    else
        return value;
}

}  // namespace PID