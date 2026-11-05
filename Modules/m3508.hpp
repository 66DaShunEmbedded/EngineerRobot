#pragma once

#ifndef MODULES_M3508_HPP
#define MODULES_M3508_HPP

#include "can_motor.hpp"
#include "pid.hpp"

#define REDUCTION_RATIO (3591.0f / 187.0f)

namespace MOTOR
{

class M3508 : public CanMotor::Motor
{
   private:
    HAL_StatusTypeDef send(int16_t output);
    Alg::Pid pid_{4.8, 2, 0, 10000, 10000, 0.001};

   public:
    uint16_t feedbackCanId() const override;
    float rpm_       = 0.0f;
    float acc_posit_ = 0.0f;
    float posit_     = 0.0f;

    M3508(CanMotor::CAN &can, uint8_t motorId) : Motor(can, motorId) {}
    void update() override;
    void setTargetRpm(float rpm);
    void setForce(float force);
};

}  // namespace MOTOR

#endif  // MODULES_M3508_HPP
