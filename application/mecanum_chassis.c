#include "mecanum_chassis.h"

// 麦克纳姆轮全向逆解
void Mecanum_Kinematics(float vx, float vy, float wz,
                        float *fl_rad, float *fr_rad, float *rl_rad, float *rr_rad)
{
  *fl_rad = ( vx - vy - (L_CHASSIS_HALF + W_CHASSIS_HALF)*wz ) / WHEEL_RADIUS;
  *fr_rad = ( vx + vy + (L_CHASSIS_HALF + W_CHASSIS_HALF)*wz ) / WHEEL_RADIUS;
  *rl_rad = ( vx + vy - (L_CHASSIS_HALF + W_CHASSIS_HALF)*wz ) / WHEEL_RADIUS;
  *rr_rad = ( vx - vy + (L_CHASSIS_HALF + W_CHASSIS_HALF)*wz ) / WHEEL_RADIUS;
}

float Radps2Rpm(float rad_s)
{
  return rad_s * 9.5493f;
}