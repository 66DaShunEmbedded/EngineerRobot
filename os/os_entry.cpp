/**
 * @file os_entry.cpp
 * @author JIANG Yicheng  RM2023 (EthenJ@outlook.sg)
 * @brief
 *
 */

#include "FreeRTOS.h"
#include "task.h"

namespace
{
constexpr uint32_t kHighestPriority = 0U;
}  // namespace

void StartApplication();

/* Dynamic allocation is not allowed (README), so delete is never called. Classes with a virtual destructor
 * still reference it (deleting destructor): defining it here keeps newlib's free() / malloc() and their
 * heap out of the image. */
void operator delete(void *ptr) noexcept
{
    (void)ptr;
    configASSERT(false);
}

void operator delete(void *ptr, size_t size) noexcept
{
    (void)ptr;
    (void)size;
    configASSERT(false);
}

extern "C"
{
    void StartRtos()
    {
        traceSTART();

        configASSERT(xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED);

        StartApplication();

        configASSERT(NVIC_GetPriority(SVCall_IRQn) == kHighestPriority);

        vTaskStartScheduler();

        configASSERT(0);
    }

#if (configSUPPORT_STATIC_ALLOCATION == 1)
    /*
      vApplicationGetIdleTaskMemory gets called when configSUPPORT_STATIC_ALLOCATION
      equals to 1 and is required for static memory allocation support.
    */
    void vApplicationGetIdleTaskMemory(StaticTask_t **idle_task_tcb_buffer,
                                       StackType_t **idle_task_stack_buffer,
                                       configSTACK_DEPTH_TYPE *idle_task_stack_size)
    {
        /* Idle task control block and stack */
        static StaticTask_t idle_tcb;
        static StackType_t idle_stack[configMINIMAL_STACK_SIZE];

        *idle_task_tcb_buffer   = &idle_tcb;
        *idle_task_stack_buffer = idle_stack;
        *idle_task_stack_size   = static_cast<uint32_t>(configMINIMAL_STACK_SIZE);
    }

#if (configUSE_TIMERS == 1)
    /*
      vApplicationGetTimerTaskMemory gets called when configSUPPORT_STATIC_ALLOCATION
      equals to 1 and is required for static memory allocation support.
    */
    void vApplicationGetTimerTaskMemory(StaticTask_t **timer_task_tcb_buffer,
                                        StackType_t **timer_task_stack_buffer,
                                        configSTACK_DEPTH_TYPE *timer_task_stack_size)
    {
        /* Timer task control block and stack */
        static StaticTask_t timer_tcb;
        static StackType_t timer_stack[configTIMER_TASK_STACK_DEPTH];

        *timer_task_tcb_buffer   = &timer_tcb;
        *timer_task_stack_buffer = timer_stack;
        *timer_task_stack_size   = static_cast<uint32_t>(configTIMER_TASK_STACK_DEPTH);
    }
#endif
#endif
}
