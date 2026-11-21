#include "m3508.hpp"

#include "math.h"
#define kMaxRpm 4000

namespace Hardware
{

constexpr float kCurrentToForce = 0.3f;  // Replace with actual conversion factor if known

uint16_t M3508::feedbackCanId() const { return 0x200 + motorId_; }

void M3508::setTargetRpm(float rpm) { pid_.setTarget(fmaxf(-kMaxRpm, fminf(rpm, kMaxRpm))); }
void M3508::setForce(float force) { output = (int16_t)(force / kCurrentToForce / 20.0 * 15000); }

void M3508::send()
{
    uint8_t data[8] = {0};

    uint16_t frameId = motorId_ > 4 ? 0x1FF : 0x200;
    uint8_t index    = (motorId_ - 1) % 4 * 2;

    data[index]     = (uint8_t)(output >> 8);
    data[index + 1] = (uint8_t)output;
    can_.addTxFrame(frameId, (uint8_t *)data, 8);
}

void M3508::update()
{
    updateConnectStatus();

    if (!isConnected_)
    {
        pid_.reset();
        return;
    }

    if (!angle_valid_)
    {
        last_angle_  = (int16_t)feedback_.angle_;
        angle_valid_ = true;
    }
    if ((int16_t)feedback_.angle_ - last_angle_ > 7000)
    {
        turn_count_--;
    }
    else if ((int16_t)feedback_.angle_ - last_angle_ < -7000)
    {
        turn_count_++;
    }
    last_angle_ = (int16_t)feedback_.angle_;

    acc_posit_ =
        ((int16_t)feedback_.angle_ + 8192.0f * turn_count_) / (8192.0f * REDUCTION_RATIO) * 2 * (float)M_PI;

    float temp_posit = acc_posit_;
    while (temp_posit > (float)M_PI)
        temp_posit -= 2 * (float)M_PI;

    while (temp_posit < -(float)M_PI)
        temp_posit += 2 * (float)M_PI;

    posit_ = temp_posit;

    output = (int16_t)pid_.update(feedback_.speed_);
}

}  // namespace Hardware
