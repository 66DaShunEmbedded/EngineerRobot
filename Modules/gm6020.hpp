#pragma once
#include "can_motor.hpp"
#include "pid.hpp"

namespace MOTOR
{
class GM6020 : public CanMotor::Motor
{
   private:
    HAL_StatusTypeDef sendVoltage(int16_t output);
    HAL_StatusTypeDef sendCurrent(int16_t output);

   public:
    uint16_t feedbackCanId() const override;
    float angleDeg    = 0.0f;
    float angleDegAcc = 0.0f;
    float acc_posit_  = 0.0f;
    float posit_      = 0.0f;

    Alg::Pid pidPos{3000, 0, 2, 2000, 200, 1e-3};
    Alg::Pid pidSpeed{14, 0, 0, 2000, 200, 1e-3};

    GM6020(CanMotor::CAN &can, uint8_t motorId) : Motor(can, motorId) {}

    void update() override;
    void setTargetPos(float target) { pidPos.setTarget(target); }
};
}  // namespace MOTOR