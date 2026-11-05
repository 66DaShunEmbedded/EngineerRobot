#include "can_motor.hpp"
#include "ibus.hpp"
#include "m3508.hpp"

void remoterTask(void *parameter);

void RxCompleteCallback(UART_HandleTypeDef *huart);

void ErrorCallback(UART_HandleTypeDef *huart);

void testM3508Task(void *parameter);

void remoterToMotorTask(void *parameter);

void callback(CAN_HandleTypeDef *hcan);

extern "C" void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan);