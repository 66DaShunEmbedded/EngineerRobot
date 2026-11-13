#include "pid.hpp"

namespace Control
{

float clamp(float value, float limit) { return value > limit ? limit : (value < -limit ? -limit : value); }

float Pid::update(float measurement)
{
    if (config.dt <= 0.0f)
    {
        return 0.0f;
    }

    state.measurement = measurement;

    state.error = state.target - measurement;

    state.p_output = config.kp * state.error;
    state.d_output = config.kd * (state.last_measurement - measurement) / config.dt;
    state.integral += config.ki * state.error * config.dt;
    state.integral = clamp(state.integral, config.integral_limit);

    state.last_measurement = state.measurement;

    state.i_output = state.integral;
    state.output   = state.p_output + state.d_output + state.i_output;
    state.output   = clamp(state.output, config.output_limit);
    return state.output;
}

void Pid::reset() { state = State{}; }

}  // namespace Control