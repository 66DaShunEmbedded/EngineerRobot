/**
 * @file diagnostic_hook.c
 * @author JIANG Yicheng  RM2023 (EthenJ@outlook.sg)
 * @brief
 *
 */

#include "FreeRTOS.h"
#include "task.h"

typedef struct
{
    const char *file;
    uint32_t line;
} AssertInfo;

volatile AssertInfo g_assert_info;

static _Noreturn void HaltSystem(void)
{
    __disable_irq();

    if ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0U)
    {
        __BKPT(0);
    }

    for (;;)
    {
    }
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    (void)task_name;

    /* One of your tasks has stack overflow hence we stop your code here.
     * To solve this problem, you may try to:
     *   1. Increase the stack size of the task
     *   2. Check if you have any recursive function */
    HaltSystem();
}

void vApplicationTaskReturnHook(void)
{
    /* One of your tasks has returned hence we stop your code here.
     * To solve this problem, you may try to:
     *   1. Check whether you have the infinite loop in your task
     *   2. Check whether you have statement that may cause the task to return (eg. return, break) */
    HaltSystem();
}

void vApplicationMallocFailedHook(void)
{
    /* Memory allocation failed hence we stop your code here.
     * We do not allow you to use dynamic memory allocation in embedded development. */
    HaltSystem();
}

void __cxa_pure_virtual(void)
{
    /* You have called a pure virtual function.
     * What are you doing??? How you pass the compilation???? Check your code!!! */
    HaltSystem();
}

int __aeabi_atexit(void *object, void (*destructor)(void *), void *dso_handle)
{
    /* Global C++ objects register their destructors here. The firmware never exits, so they are never
     * run: not registering them keeps newlib's exit / stdio / malloc machinery (~0.9 KB RAM) out. */
    (void)object;
    (void)destructor;
    (void)dso_handle;
    return 0;
}

void exit(int status)
{
    /* Referenced by newlib's crt0 only (Reset_Handler calls main, which never returns). The library
     * version would link newlib's stdio exit handling (FILE table, ~0.4 KB RAM). */
    (void)status;
    HaltSystem();
}

_Noreturn void AssertFailed(const char *file, uint32_t line)
{
    g_assert_info.file = file;
    g_assert_info.line = line;

    HaltSystem();
}
