#include "gm6020.hpp"

#include "math.h"

namespace MOTOR
{

uint16_t GM6020::feedbackCanId() const { return 0x204 + motorId_; }

HAL_StatusTypeDef GM6020::sendVoltage(int16_t output)
{
    const uint32_t frameId = motorId_ <= 4 ? 0x1FF : 0x2FF;
    return can_.sendMotorCommand(frameId, motorId_, output);
}

HAL_StatusTypeDef GM6020::sendCurrent(int16_t output)
{
    const uint32_t frameId = motorId_ <= 4 ? 0x1FE : 0x2FE;
    return can_.sendMotorCommand(frameId, motorId_, output);
}

void GM6020::update()
{
    updateConnectStatus();
    if (!isConnected_)
    {
        pidPos.Reset();
        pidSpeed.Reset();
        return;
    }
    static int16_t count      = 0;
    static int16_t last_angle = feedback_.angle_;
    if ((int16_t)feedback_.angle_ - last_angle > 7000)
    {
        count--;
    }
    else if ((int16_t)feedback_.angle_ - last_angle < -7000)
    {
        count++;
    }
    last_angle = (int16_t)feedback_.angle_;
    acc_posit_ = ((int16_t)feedback_.angle_ + 8192.0f * count) / 8192.0f * 2 * (float)M_PI;

    float temp_posit = acc_posit_;
    while (temp_posit > (float)M_PI)
    {
        temp_posit -= 2 * (float)M_PI;
    }
    while (temp_posit < -(float)M_PI)
    {
        temp_posit += 2 * (float)M_PI;
    }
    posit_ = temp_posit;

    float target_output = pidPos.update(posit_);
    pidSpeed.setTarget(target_output);
    float speed_output = pidSpeed.update(feedback_.speed_);
    sendCurrent((int16_t)speed_output);
}
}  // namespace MOTOR