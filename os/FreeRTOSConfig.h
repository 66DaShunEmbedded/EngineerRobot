/**
 * @file FreeRTOSConfig.h
 * @author LI Ruimi  RM2027 (rlidf@connect.ust.hk)
 *
 */

#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include "diagnostic_config.h"
#include "os_port.h"

/*-----------------------------------------------------------
 * Application specific definitions.
 *
 * These definitions should be adjusted for your particular hardware and
 * application requirements.
 *
 * THESE PARAMETERS ARE DESCRIBED WITHIN THE 'CONFIGURATION' SECTION OF THE
 * FreeRTOS API DOCUMENTATION AVAILABLE ON THE FreeRTOS.org WEB SITE.
 *
 * See http://www.freertos.org/a00110.html
 *----------------------------------------------------------*/

/* Ensure definitions are only used by the compiler, and not by the assembler. */
#if defined(__ICCARM__) || defined(__CC_ARM) || defined(__GNUC__)
#include <stdint.h>
extern uint32_t SystemCoreClock;
#endif

/******************************************************************************/
/* Hardware description related definitions. **********************************/
/******************************************************************************/
#define configCPU_CLOCK_HZ (SystemCoreClock)

/******************************************************************************/
/* Scheduling behaviour related definitions. **********************************/
/******************************************************************************/
#define configTICK_RATE_HZ                      ((TickType_t)1000)
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 1
#define configUSE_TICKLESS_IDLE                 0
#define configMAX_PRIORITIES                    (16)
#define configMINIMAL_STACK_SIZE                ((uint16_t)128)
#define configMAX_TASK_NAME_LEN                 (16)
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD                 1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES   1
#define configQUEUE_REGISTRY_SIZE               8
#define configENABLE_BACKWARD_COMPATIBILITY     0
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS 0
#define configUSE_MINI_LIST_ITEM                1
#define configSTACK_DEPTH_TYPE                  size_t

/* Defaults to size_t for backward compatibility, but can be changed
 * if lengths will always be less than the number of bytes in a size_t. */
#define configMESSAGE_BUFFER_LENGTH_TYPE size_t

// #define configHEAP_CLEAR_MEMORY_ON_FREE 1

#define configUSE_NEWLIB_REENTRANT 0

/******************************************************************************/
/* Software timer related definitions. ****************************************/
/******************************************************************************/
/* Off: no software timer is used, and the timer service task costs ~1.3 KB RAM (stack, TCB, queue).
 * Set to 1 (and INCLUDE_xTimerPendFunctionCall) to use xTimerCreateStatic() again. */
#define configUSE_TIMERS             0
#define configTIMER_TASK_PRIORITY    (configMAX_PRIORITIES - 1)
#define configTIMER_TASK_STACK_DEPTH 256
#define configTIMER_QUEUE_LENGTH     10

/******************************************************************************/
/* Event Group related definitions. *******************************************/
/******************************************************************************/
#define configUSE_EVENT_GROUPS 1

/******************************************************************************/
/* Stream Buffer related definitions. *****************************************/
/******************************************************************************/
#define configUSE_STREAM_BUFFERS 1

/******************************************************************************/
/* Memory allocation related definitions. *************************************/
/******************************************************************************/
#define configSUPPORT_STATIC_ALLOCATION  1
#define configSUPPORT_DYNAMIC_ALLOCATION 0
// #define configTOTAL_HEAP_SIZE ((size_t)15 * 1024)
// #define configAPPLICATION_ALLOCATED_HEAP 0
// #define configSTACK_ALLOCATION_FROM_SEPARATE_HEAP 0
// #define configENABLE_HEAP_PROTECTOR 0

/******************************************************************************/
/* Interrupt nesting behaviour configuration. *********************************/
/******************************************************************************/
/* The lowest interrupt priority that can be used in a call to a "set priority"
 * function. */
#define helperLIBRARY_LOWEST_INTERRUPT_PRIORITY 15

/* The highest interrupt priority that can be used by any interrupt service
 * routine that makes calls to interrupt safe FreeRTOS API functions.  DO NOT
 * CALL INTERRUPT SAFE FREERTOS API FUNCTIONS FROM ANY INTERRUPT THAT HAS A
 * HIGHER PRIORITY THAN THIS! (higher priorities are lower numeric values. */
#define helperLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5

/* Cortex-M specific definitions. */
#ifdef __NVIC_PRIO_BITS
/* __NVIC_PRIO_BITS is provided by CMSIS. */
#define helperPRIO_BITS __NVIC_PRIO_BITS
#else
#define helperPRIO_BITS 4
#endif

/* Interrupt priorities used by the kernel port layer itself.  These are generic
 * to all Cortex-M ports, and do not rely on any particular library functions. */
#define configKERNEL_INTERRUPT_PRIORITY (helperLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - helperPRIO_BITS))

/* !!!! configMAX_SYSCALL_INTERRUPT_PRIORITY must not be set to zero !!!!
See http://www.FreeRTOS.org/RTOS-Cortex-M3-M4.html. */
#define configMAX_SYSCALL_INTERRUPT_PRIORITY (helperLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - helperPRIO_BITS))

/******************************************************************************/
/* Hook and callback function related definitions. ****************************/
/******************************************************************************/
#define configUSE_IDLE_HOOK                0
#define configUSE_TICK_HOOK                0
#define configUSE_MALLOC_FAILED_HOOK       1
#define configUSE_DAEMON_TASK_STARTUP_HOOK 0
#define configUSE_SB_COMPLETED_CALLBACK    1
#define configCHECK_FOR_STACK_OVERFLOW     2

/******************************************************************************/
/* Run time and task stats gathering related definitions. *********************/
/******************************************************************************/
/* Per-task CPU time, reported to the Raspberry Pi (Application/Src/pi_task.cpp, TASKS message).
 * Clock: the DWT cycle counter (SystemCoreClock, 32 bit: wraps every ~60 s at 72 MHz, so read deltas
 * more often than that). Costs one register read per context switch. */
#define configGENERATE_RUN_TIME_STATS 1
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS()             \
    do                                                       \
    {                                                        \
        CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;      \
        DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;                 \
    } while (0)
#define portGET_RUN_TIME_COUNTER_VALUE() (DWT->CYCCNT)
// #define configSTATS_BUFFER_MAX_LENGTH 65535
// #define configUSE_STATS_FORMATTING_FUNCTIONS 0
#define configUSE_TRACE_FACILITY RM_ENABLE_SYSTEMVIEW

/******************************************************************************/
/* Co-routine related definitions. ********************************************/
/******************************************************************************/
#define configUSE_CO_ROUTINES 0
// #define configMAX_CO_ROUTINE_PRIORITIES 1

/******************************************************************************/
/* Debugging assistance. ******************************************************/
/******************************************************************************/
#define configASSERT(x) RM_ASSERT(x)

/******************************************************************************/
/* ARMv7-M and ARMv8-M port Specific Configuration definitions. ***************/
/******************************************************************************/
#define configCHECK_HANDLER_INSTALLATION 1

/******************************************************************************/
/* Definitions that include or exclude functionality. *************************/
/******************************************************************************/
/* Set the following configUSE_* constants to 1 to include the named feature in
 * the build, or 0 to exclude the named feature from the build. */
#define configUSE_TASK_NOTIFICATIONS   1
#define configUSE_MUTEXES              1
#define configUSE_RECURSIVE_MUTEXES    1
#define configUSE_COUNTING_SEMAPHORES  1
#define configUSE_QUEUE_SETS           0
#define configUSE_APPLICATION_TASK_TAG 1

/* Set the following INCLUDE_* constants to 1 to incldue the named API function,
 * or 0 to exclude the named API function.  Most linkers will remove unused
 * functions even when the constant is 1. */
#define INCLUDE_vTaskPrioritySet            1
#define INCLUDE_uxTaskPriorityGet           1
#define INCLUDE_vTaskDelete                 1
#define INCLUDE_vTaskSuspend                1
#define INCLUDE_vTaskDelayUntil             1
#define INCLUDE_vTaskDelay                  1
#define INCLUDE_xTaskGetSchedulerState      1
#define INCLUDE_xTaskGetCurrentTaskHandle   1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_xTaskGetIdleTaskHandle      1
#define INCLUDE_eTaskGetState               1
#define INCLUDE_xEventGroupSetBitFromISR    1
#define INCLUDE_xTimerPendFunctionCall      0
#define INCLUDE_xTaskAbortDelay             1
#define INCLUDE_xTaskGetHandle              0
#define INCLUDE_xTaskResumeFromISR          1

#define INCLUDE_xQueueGetMutexHolder 1

/* SystemView */
#if RM_ENABLE_SYSTEMVIEW
#include "SEGGER_SYSVIEW_FreeRTOS.h"
#endif

#endif /* FREERTOS_CONFIG_H */
