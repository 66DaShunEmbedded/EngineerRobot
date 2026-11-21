#pragma once

#ifndef MODULES_M3508_HPP
#define MODULES_M3508_HPP

#include "can_motor/can_motor.hpp"
#include "pid/pid.hpp"

#define REDUCTION_RATIO (3591.0f / 187.0f)

namespace Hardware
{

class M3508 : public Hardware::Motor
{
   private:
    Control::Pid pid_{4.8, 2, 0, 10000, 10000, 0.001};
    // Multi-turn tracking, per motor (was function-static: all M3508s shared one counter)
    int16_t turn_count_ = 0;
    int16_t last_angle_ = 0;
    bool angle_valid_   = false;

   public:
    void send();
    uint16_t feedbackCanId() const override;
    float rpm_       = 0.0f;
    float acc_posit_ = 0.0f;
    float posit_     = 0.0f;
    int16_t output   = 0;

    M3508(Hardware::CAN &can, uint8_t motorId) : Motor(can, motorId) {}
    void update() override;
    void setTargetRpm(float rpm);
    void setForce(float force);
};

}  // namespace Hardware

#endif  // MODULES_M3508_HPP
