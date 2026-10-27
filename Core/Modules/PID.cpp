#include "PID.hpp"
#define max(a, b) a > b ? a : b
#define min(a, b) a < b ? a : b

namespace Modules {

float PID::calculate(float measurement) {
  state.current = measurement;
  state.error = param.target - state.current;

  state.integral += param.ki * state.error * param.dt / 1000.0;

  state.pOutput = param.kp * state.error;
  state.iOutput = state.integral;
  state.dOutput = param.kd * (state.previousMeasurement - state.current) /
                  param.dt * 1000.0;

  state.previousMeasurement = state.current;

  state.output = pidClampMinMax(state.pOutput + state.iOutput + state.dOutput);

  return state.output;
}

void PID::setK(float kp_ = -1, float ki_ = -1, float kd_ = -1) {
  if (kp_ > 0)
    param.kp = kp_;
  if (ki_ > 0)
    param.ki = ki_;
  if (kd_ > 0)
    param.kd = kd_;
};

void PID::setTarget(float target_) { param.target = target_; }

void PID::setDt(float dt_) { param.dt = dt_; }

void PID::resetPIDState() {
  state.integral = 0;
  state.previousMeasurement = 0;
}

float PID::pidClampMinMax(const float input) {
  return max(-param.range, (min(param.range, input)));
};

void PID::setRange(const float range_) { param.range = range_; }
float PID::filter(float input) {
  lastOutput = 0.0f * lastOutput + 1.0f * input;
  return lastOutput;
}
} // namespace Modules

/*
Todo: Implement your functions or classes here
*/