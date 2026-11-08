#include "chassis_task.hpp"

#include "math.h"
#include "mecanum_chassis/mecanum_chassis.hpp"

namespace Control
{

void ChassisController::Update()
{
    wheels_[0]->update();
    wheels_[1]->update();
    wheels_[2]->update();
    wheels_[3]->update();

    uint8_t pdata[8] = {(uint8_t)(wheels_[0]->output >> 8),
                        (uint8_t)(wheels_[0]->output & 0xFF),
                        (uint8_t)(wheels_[2]->output >> 8),
                        (uint8_t)(wheels_[2]->output & 0xFF),
                        (uint8_t)(wheels_[3]->output >> 8),
                        (uint8_t)(wheels_[3]->output & 0xFF),
                        (uint8_t)(wheels_[1]->output >> 8),
                        (uint8_t)(wheels_[1]->output & 0xFF)};

    can_->addTxFrame(0x200, pdata, 8);
}

void ChassisController::setTargetVelocity(float vx, float vy, float wz)
{
    ramp2d(vx, vy);
    static float wheel_rpm[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    Control::calculate(config_, curr_vx, curr_vy, wz, wheel_rpm);
    for (int i = 0; i < 4; ++i)
    {
        wheels_[i]->setTargetRpm(wheel_rpm[i]);
    }
}

void ChassisController::ramp2d(float vx, float vy)
{
    float dvx         = vx - curr_vx;
    float dvy         = vy - curr_vy;
    float dv_norm     = sqrtf(dvx * dvx + dvy * dvy);
    float a_curr_norm = sqrtf(curr_ax * curr_ax + curr_ay * curr_ay);

    if (dv_norm < 1.0f && a_curr_norm < 10.0f)
    {
        curr_vx = vx;
        curr_vy = vy;
        curr_ax = 0.0f;
        curr_ay = 0.0f;
        return;
    }

    float dot_va = dvx * curr_ax + dvy * curr_ay;
    if (dot_va < 0.0f)
    {
        curr_ax *= 0.2f;
        curr_ay *= 0.2f;
    }

    float a_stop_envelope = sqrtf(2.0f * max_jerk * dv_norm);
    float a_des_mag       = (a_stop_envelope < max_accel) ? a_stop_envelope : max_accel;

    float ax_des = 0.0f, ay_des = 0.0f;
    if (dv_norm > 1e-4f)
    {
        ax_des = (dvx / dv_norm) * a_des_mag;
        ay_des = (dvy / dv_norm) * a_des_mag;
    }

    float dax     = ax_des - curr_ax;
    float day     = ay_des - curr_ay;
    float da_norm = sqrtf(dax * dax + day * day);
    float max_da  = max_jerk * 0.001f;

    if (da_norm > max_da)
    {
        float scale = max_da / da_norm;
        curr_ax += dax * scale;
        curr_ay += day * scale;
    }
    else
    {
        curr_ax = ax_des;
        curr_ay = ay_des;
    }

    curr_vx += curr_ax * 0.001f;
    curr_vy += curr_ay * 0.001f;
}

}  // namespace Control

extern "C" void ERControllTask(void *parameter) {

};