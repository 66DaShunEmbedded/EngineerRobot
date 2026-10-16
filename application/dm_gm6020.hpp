#ifndef DM_GM6020_HPP
#define DM_GM6020_HPP

#include "stm32f1xx_hal.h" // 直接引入HAL头文件，不要只靠main.h

// GM6020 电机反馈数据结构体
typedef struct
{
    uint16_t id;          // 电机反馈ID (例如 0x205)
    int16_t angle;        // 机械角度 (0~8191 映射为 0~360度)
    int16_t speed;        // 转速 (RPM)
    int16_t current;      // 实际转矩电流
    uint8_t temperature;  // 温度 (摄氏度)
} GM6020_TypeDef;

// 外部引用电机实例 (让别的文件也能读取电机数据)
extern GM6020_TypeDef gm6020;

/**
 * @brief  GM6020 CAN初始化: 配置过滤器, 开启CAN接收通知
 * @param  hcan 指向CAN句柄的指针 (例如 &hcan1)
 */
void GM6020_Init(CAN_HandleTypeDef *hcan);

/**
 * @brief  发送电流指令控制 GM6020
 * @param  id1       电机1的ID (1~4)
 * @param  current1  电机1的电流 (-16384 ~ 16384)
 * @param  id2       电机2的ID (1~4)
 * @param  current2  电机2的电流 (-16384 ~ 16384)
 */
void GM6020_Send(uint8_t id1, int16_t current1, uint8_t id2, int16_t current2);

#endif