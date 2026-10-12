/**
 * @file app_entry.cpp
 */

#include "FreeRTOS.h"
#include "main.h"
#include "task.h"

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
    RM_DEBUG_BREAK();

    TaskHandle_t blink_task = xTaskCreateStatic(BlinkTask,
                                                "blink",
                                                configMINIMAL_STACK_SIZE,
                                                nullptr,
                                                tskIDLE_PRIORITY + 1U,
                                                blink_task_stack,
                                                &blink_task_tcb);
    configASSERT(blink_task != nullptr);
}
