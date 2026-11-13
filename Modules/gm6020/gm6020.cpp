#include "gm6020.hpp"

#include "math.h"

namespace Hardware
{

uint16_t GM6020::feedbackCanId() const { return 0x204 + motorId_; }

void GM6020::sendCurrent()
{
    uint8_t data[8] = {0, 0, 0, 0, 0, 0, 0, 0};

    uint16_t frameId = motorId_ > 4 ? 0x2FE : 0x1FE;
    uint8_t index    = (motorId_ - 1) % 4 * 2;

    data[index]     = (uint8_t)(output >> 8);
    data[index + 1] = (uint8_t)output;
    can_.addTxFrame(frameId, (uint8_t *)data, 8);
}

void GM6020::update()
{
    updateConnectStatus();
    if (!isConnected_)
    {
        pidPos.reset();
        pidSpeed.reset();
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

    float target_output = pidPos.update(acc_posit_);
    pidSpeed.setTarget(target_output);
    float speed_output = pidSpeed.update(feedback_.speed_);
    output             = (int16_t)(speed_output + tff);
}
}  // namespace Hardware