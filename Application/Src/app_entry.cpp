/**
 * @file app_entry.cpp
 */

#include "FreeRTOS.h"
#include "global_event.hpp"
#include "main.h"
#include "showoff.hpp"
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

StackType_t showofftask_task_stack[configMINIMAL_STACK_SIZE * 2];
StaticTask_t showofftask_tcb;

}  // namespace

/**
 * @brief Start the application
 */
void StartApplication()
{
    // MainTask::init();

    xTaskCreateStatic(MainTask::remoterTask,
                      "remoter",
                      configMINIMAL_STACK_SIZE * 2,
                      nullptr,
                      1U,
                      remoter_task_stack,
                      &remoter_task_tcb);

    xTaskCreateStatic(MainTask::remoterToMotorTask,
                      "remoterToMotor",
                      configMINIMAL_STACK_SIZE * 2,
                      nullptr,
                      1U,
                      remoter_to_motor_task_stack,
                      &remoter_to_motor_task_tcb);

    xTaskCreateStatic(
        MainTask::armTask, "arm", configMINIMAL_STACK_SIZE * 2, nullptr, 1U, arm_task_stack, &arm_task_tcb);

    xTaskCreateStatic(MainTask::canBusTask,
                      "canbus",
                      configMINIMAL_STACK_SIZE * 2,
                      nullptr,
                      1U,
                      canbustask_task_stack,
                      &canbustask_tcb);

    xTaskCreateStatic(ShowOff::ShowOffTaskEntry,
                      "showoff",
                      configMINIMAL_STACK_SIZE * 2,
                      nullptr,
                      1U,
                      showofftask_task_stack,
                      &showofftask_tcb);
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
