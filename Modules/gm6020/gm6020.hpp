#pragma once
#include "can_motor/can_motor.hpp"
#include "pid/pid.hpp"

namespace Hardware
{

class GM6020 : public Hardware::Motor
{
   private:
   public:
    void sendCurrent();
    uint16_t feedbackCanId() const override;
    int16_t output    = 0;
    float angleDeg    = 0.0f;
    float angleDegAcc = 0.0f;
    float acc_posit_  = 0.0f;
    float posit_      = 0.0f;
    float tff         = 0.0f;

    Control::Pid pidPos{0, 0, 0, 4000, 2000, 5e-3};
    Control::Pid pidSpeed{14, 0, 0, 8000, 200, 5e-3};

    GM6020(Hardware::CAN &can, uint8_t motorId) : Motor(can, motorId) {}

    void update() override;
    void setTf(float tff_) { tff = tff_; }
    void setTargetPos(float target) { pidPos.setTarget(target); }
};
}  // namespace Hardware