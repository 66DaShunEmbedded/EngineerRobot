#include "mecanum_chassis.hpp"

#include <math.h>

#define RAD_S_TO_RPM (60.0f / (2.0f * M_PI))
#define RPM_TO_RAD_S ((2.0f * M_PI) / 60.0f)
namespace Control
{
void calculate(const Mecanum_Config_t &config, float vx, float vy, float wz, float wheel_rpm[4])
{
    float k = (config.half_wheelbase + config.half_track) * 75 / 55.0f / config.k;

    float v_fl = (vx - vy) - k * wz;
    float v_fr = (vx + vy) + k * wz;
    float v_bl = vx + vy - k * wz;
    float v_br = vx - vy + k * wz;

    float factor = RAD_S_TO_RPM / config.wheel_radius * 55 * config.k;
    wheel_rpm[0] = v_fl * factor;
    wheel_rpm[1] = v_fr * factor * -1;
    wheel_rpm[2] = v_bl * factor;
    wheel_rpm[3] = v_br * factor * -1;

    // if (config.max_wheel_rpm > 0.0f)
    // {
    //     float max_abs_rpm = 0.0f;
    //     for (int i = 0; i < 4; i++)
    //     {
    //         float abs_rpm = fabsf(wheel_rpm[i]);
    //         if (abs_rpm > max_abs_rpm)
    //         {
    //             max_abs_rpm = abs_rpm;
    //         }
    //     }
    //     if (max_abs_rpm > config.max_wheel_rpm)
    //     {
    //         float scale = config.max_wheel_rpm / max_abs_rpm;
    //         for (int i = 0; i < 4; i++)
    //         {
    //             wheel_rpm[i] *= scale;
    //         }
    //     }
    // }
}
}  // namespace Control