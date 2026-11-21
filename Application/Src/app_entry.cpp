/**
 * @file app_entry.cpp
 */

#include "FreeRTOS.h"
#include "app_tasks.hpp"
#include "global_event.hpp"
#include "main.h"
#include "pi_task.hpp"
#include "task.h"

namespace
{

StackType_t arm_task_stack[configMINIMAL_STACK_SIZE * 2];
StaticTask_t arm_task_tcb;

StackType_t remoter_task_stack[configMINIMAL_STACK_SIZE * 2];
StaticTask_t remoter_task_tcb;

StackType_t remoter_to_motor_task_stack[configMINIMAL_STACK_SIZE * 2];
StaticTask_t remoter_to_motor_task_tcb;

StackType_t canbustask_task_stack[configMINIMAL_STACK_SIZE * 2];
StaticTask_t canbustask_tcb;

StackType_t pilink_task_stack[configMINIMAL_STACK_SIZE * 2];
StaticTask_t pilink_task_tcb;

// Handles for the stack / CPU telemetry sent to the Pi (pi_task.cpp)
constexpr uint32_t kMaxAppTasks = 8U;
TaskHandle_t app_task_handles[kMaxAppTasks];
uint32_t app_task_count = 0U;

void Remember(TaskHandle_t handle)
{
    if (handle != nullptr && app_task_count < kMaxAppTasks)
        app_task_handles[app_task_count++] = handle;
}

}  // namespace

uint32_t MainTask::appTasks(TaskHandle_t const **list)
{
    *list = app_task_handles;
    return app_task_count;
}

/**
 * @brief Start the application
 */
void StartApplication()
{
    // MainTask::init();

    Remember(xTaskCreateStatic(MainTask::remoterTask,
                               "remoter",
                               configMINIMAL_STACK_SIZE * 2,
                               nullptr,
                               1U,
                               remoter_task_stack,
                               &remoter_task_tcb));

    Remember(xTaskCreateStatic(MainTask::remoterToMotorTask,
                               "remoterToMotor",
                               configMINIMAL_STACK_SIZE * 2,
                               nullptr,
                               1U,
                               remoter_to_motor_task_stack,
                               &remoter_to_motor_task_tcb));

    Remember(xTaskCreateStatic(
        MainTask::armTask, "arm", configMINIMAL_STACK_SIZE * 2, nullptr, 1U, arm_task_stack, &arm_task_tcb));

    Remember(xTaskCreateStatic(MainTask::canBusTask,
                               "canbus",
                               configMINIMAL_STACK_SIZE * 2,
                               nullptr,
                               1U,
                               canbustask_task_stack,
                               &canbustask_tcb));

    // Raspberry Pi link: display + audio stream, LED strip, power monitor, debug data (pi_task.hpp)
    Remember(xTaskCreateStatic(MainTask::piLinkTask,
                               "pilink",
                               configMINIMAL_STACK_SIZE * 2,
                               nullptr,
                               1U,
                               pilink_task_stack,
                               &pilink_task_tcb));

    // if (xTaskCreateStatic(MainTask::testDMJ4310FeedbackTask,
    //                       "dmJ4310Feedback",
    //                       configMINIMAL_STACK_SIZE * 2,
    //                       nullptr,
    //                       1U,
    //                       dm_j4310_task_stack,
    //                       &dm_j4310_task_tcb) == nullptr)
    //     Error_Handler();

    // if (xTaskCreateStatic(
    //         MainTask::testGM6020Task, "gm6020", configMINIMAL_STACK_SIZE * 2, nullptr, 1U, gm6020_task_stack,
    //         &gm6020_task_tcb)
    //         ==
    //     nullptr)
    //     Error_Handler();
}
