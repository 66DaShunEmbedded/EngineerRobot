/**
 * @file diagnostic_config.h
 * @author LI Ruimi  RM2027 (rlidf@connect.ust.hk)
 * @brief Project diagnostic and trace configuration.
 */

#pragma once

#include <stdint.h>

#if defined(STM32F103xB)
#include "stm32f1xx.h"
#else
#error "Incompatible chip"
#endif

/* User configuration. */
/* Set to 1 to compile and enable SEGGER SystemView, or 0 to remove it.
 * Off by default: its RTT buffers take ~4 KB of the 20 KB RAM, which the Pi link stream buffer needs.
 * Per-task CPU / stack use is reported to the Raspberry Pi instead (TASKS message, web page).
 * To trace, shrink SEGGER_SYSVIEW_RTT_BUFFER_SIZE / BUFFER_SIZE_UP or PL_PACKET_MAX first. */
#define RM_ENABLE_SYSTEMVIEW 0

/* Set to 1 to enable RM_DEBUG_BREAK() and RM_DEBUG_ASSERT(), or 0 to compile them out. */
#define RM_ENABLE_DEBUG_BREAK 1

/* Assertion policy values. DO NOT Modify! */
#define RM_ASSERT_MODE_BREAK 0
#define RM_ASSERT_MODE_HALT  1
/* Select whether RM_ASSERT() halts the system or only triggers a breakpoint. */
#define RM_ASSERT_MODE RM_ASSERT_MODE_HALT

/* Diagnostic handlers. */
#ifdef __cplusplus
extern "C"
{
#endif

    void vApplicationTaskReturnHook(void);

#ifdef __cplusplus
    [[noreturn]] void AssertFailed(const char *file, uint32_t line);
#else
_Noreturn void AssertFailed(const char *file, uint32_t line);
#endif

#ifdef __cplusplus
}
#endif

/* Debug-only break and assertion helpers. */
#if (RM_ENABLE_DEBUG_BREAK == 1)

#define RM_DEBUG_BREAK()                                              \
    do                                                                \
    {                                                                 \
        if ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0U) \
        {                                                             \
            __BKPT(0);                                                \
        }                                                             \
    } while (0)

#define RM_DEBUG_ASSERT(condition) \
    do                             \
    {                              \
        if (!(condition))          \
        {                          \
            RM_DEBUG_BREAK();      \
        }                          \
    } while (0)

#elif (RM_ENABLE_DEBUG_BREAK == 0)
#define RM_DEBUG_BREAK()           ((void)0)
#define RM_DEBUG_ASSERT(condition) ((void)0)
#else
#error "RM_ENABLE_DEBUG_BREAK must be 0 or 1"
#endif

/* Runtime assertion policy. */
#if (RM_ASSERT_MODE == RM_ASSERT_MODE_HALT)

#define RM_ASSERT(condition)                  \
    do                                        \
    {                                         \
        if (!(condition))                     \
        {                                     \
            AssertFailed(__FILE__, __LINE__); \
        }                                     \
    } while (0)

#elif (RM_ASSERT_MODE == RM_ASSERT_MODE_BREAK)

#define RM_ASSERT(condition)                                              \
    do                                                                    \
    {                                                                     \
        if (!(condition))                                                 \
        {                                                                 \
            if ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0U) \
            {                                                             \
                __BKPT(0);                                                \
            }                                                             \
        }                                                                 \
    } while (0)

#else
#error "RM_ASSERT_MODE must be RM_ASSERT_MODE_BREAK or RM_ASSERT_MODE_HALT"
#endif

/* FreeRTOS task-return hook. */
#define configTASK_RETURN_ADDRESS vApplicationTaskReturnHook
