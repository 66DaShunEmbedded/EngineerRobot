#ifndef __M3508_MOTOR_H
#define __M3508_MOTOR_H

#include "main.h"

// M3508电机结构体
typedef struct
{
  uint16_t encoder;    // 编码器原始值
  int16_t  speed_rpm;   // 电机转速 rpm
  int16_t  current;     // 实际电流
  uint8_t  temp;        // 电机温度

  int16_t target_current; // 目标输出电流
}M3508_MotorTypeDef;

#define M3508_NUM   4
extern M3508_MotorTypeDef m3508[M3508_NUM];

void M3508_Motor_Data_Parse(uint32_t std_id, uint8_t *rx_buf);
void M3508_Send_Current(int16_t iq1, int16_t iq2, int16_t iq3, int16_t iq4);

#endif