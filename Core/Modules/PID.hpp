// Todo: Declare your functions or classes(Bonus) here

// You may modify this file to a more OOP method if you prefer

// This is just a starter code to make your life easier. You may and should
// modify it to add functionalities.

#pragma once
#include "main.h"

namespace Modules {
class PID {
private:
  struct PARAM {
    float target;

    float kp;
    float ki;
    float kd;

    uint16_t dt;

    float range = 0;
  } param;

  struct STATE {
    float current;
    float error;

    float pOutput;
    float dOutput;
    float iOutput;

    float integral;
    float previousMeasurement;

    float output;
  } state;

  float lastOutput = 0;

public:
  void setDt(float dt_);
  void setTarget(float target_);
  void setK(float kp_, float ki_, float kd_);

  /**
   * @brief Calculate the PID output.
   * @param measurement The current value.
   * @return The PID output.
   */
  float calculate(float measurement);

  /**
   * @brief Reset PID state.
   * @param integral The integral term to be reset.
   * @param previousError The previous error term to be reset.
   */
  void resetPIDState();

  /**
   * @brief Clamp the input value to be within the range [-value, value].
   * @param input The input value.
   * @param value The absolute value limit.
   * @return The clamped value.
   */
  float pidClampMinMax(const float input);

  void setRange(const float range_);

  float filter(float input);

  PID(float target_, float kp_, float ki_, float kd_, uint16_t dt_)
      : param{target_, kp_, ki_, kd_, dt_} {}
};

} // namespace Modules