#pragma once

#include "can.h"

namespace MainTask
{

typedef enum class State1
{
    LEFT,
    RIGHT,
    MID
} DIR;

void init();

void remoterTask(void *parameter);

void RxCompleteCallback(UART_HandleTypeDef *huart, uint16_t Size);

void ErrorCallback(UART_HandleTypeDef *huart);

void remoterToMotorTask(void *parameter);

void armTask(void *parameter);

void canBusTask(void *parameter);

extern "C" void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan);
}  // namespace MainTask
