#ifndef MECANUM_H
#define MECANUM_H

namespace Mecanum
{
typedef struct
{
    float wheel_radius;
    float half_track;
    float half_wheelbase;

    bool invert[4];

} Mecanum_Config_t;

void calculate(const Mecanum_Config_t &config, float vx, float vy, float wz, float wheel_rpm[4]);
}  // namespace Mecanum

#endif  // MECANUM_H
