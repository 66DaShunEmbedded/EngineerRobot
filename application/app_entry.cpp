/**
 * @file app_entry.cpp
 */

#include "FreeRTOS.h"
#include "global_event.hpp"
#include "main.h"
#include "task.h"

namespace
{

StackType_t init_task_stack[configMINIMAL_STACK_SIZE];
StaticTask_t init_task_tcb;

StackType_t testm3508_task_stack[configMINIMAL_STACK_SIZE];
StaticTask_t testm3508_task_tcb;
}  // namespace

/**
 * @brief Start the application
 */
void StartApplication()
{
    xTaskCreateStatic(remoterTask, "init", configMINIMAL_STACK_SIZE, nullptr, 1U, init_task_stack, &init_task_tcb);
    xTaskCreateStatic(remoterToMotorTask,
                      "remoterToMotor",
                      configMINIMAL_STACK_SIZE,
                      nullptr,
                      1U,
                      testm3508_task_stack,
                      &testm3508_task_tcb);
    // xTaskCreateStatic(
    //     testM3508Task, "testM3508", configMINIMAL_STACK_SIZE, nullptr, 1U, testm3508_task_stack,
    //     &testm3508_task_tcb);
}

extern "C" void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan);