#ifndef __MECANUM_CHASSIS_H
#define __MECANUM_CHASSIS_H

// 底盘参数
#define WHEEL_RADIUS     0.076f     //麦轮半径 m
#define L_CHASSIS_HALF    0.20f      //前后半长 L
#define W_CHASSIS_HALF    0.18f      //左右半宽 W

// 输出四个轮目标转速 rad/s
void Mecanum_Kinematics(float vx, float vy, float wz,
                        float *fl_rad, float *fr_rad, float *rl_rad, float *rr_rad);
// rad/s → rpm转换
float Radps2Rpm(float rad_s);

#endif