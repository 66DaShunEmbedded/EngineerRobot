/**
 * @file app_entry.cpp
 */

#include "FreeRTOS.h"
#include "main.h"
#include "task.h"
#include "can.h"
#include "dm_j4310_can.hpp"
#include "dm_j4310_config.hpp"

namespace
{
StackType_t blink_task_stack[configMINIMAL_STACK_SIZE];
StaticTask_t blink_task_tcb;

void BlinkTask(void *parameters)
{
    static_cast<void>(parameters);

    HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET);

    while (true)
    {
        HAL_GPIO_TogglePin(LED1_GPIO_Port, LED1_Pin);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

}  // namespace

/**
 * @brief Start the application
 */
void StartApplication()
{
    xTaskCreateStatic(
        BlinkTask,
        "blink",
        configMINIMAL_STACK_SIZE,
        nullptr,
        1U,
        blink_task_stack,
        &blink_task_tcb);

    // 配置未确认时，保留LED任务，不启动电机通信
    if (!Modules::kJ4310CommunicationConfigured)
    {
        return;
    }

    if (!Modules::InitJ4310Can(
            Modules::kJ4310TaskConfig.motor.feedback_id))
    {
        Error_Handler();
        return;
    }

    if (!Modules::StartJ4310Task(
            Modules::kJ4310TaskConfig,
            Modules::SendJ4310Can))
    {
        HAL_CAN_Stop(&hcan);
        Error_Handler();
        return;
    }
}
