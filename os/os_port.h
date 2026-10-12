/**
 * @file os_port.h
 *
 */

#pragma once

/* Map the FreeRTOS port exception handlers to their CMSIS standard names. */
#define vPortSVCHandler     SVC_Handler
#define xPortPendSVHandler  PendSV_Handler

/* HAL and FreeRTOS share SysTick. Core/Src/stm32f1xx_it.c calls the
 * FreeRTOS tick handler from SysTick_Handler(), so no direct mapping is used. */
// #define xPortSysTickHandler SysTick_Handler
