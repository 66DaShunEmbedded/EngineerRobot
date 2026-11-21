/*
 * Raspberry Pi link task: everything that talks to the Pi (one USB wire, CH340 on USART2).
 *
 *   - media stream: WS2812 matrix frames (PA1) + PWM audio (PB8), rendered on the Pi (Modules/pi_link)
 *   - LED strip around the car (PA0): effects rendered here, configured by the Pi (strip_effects.hpp)
 *   - input power monitor (PA4): state / voltage / events to the Pi (Modules/power_monitor)
 *   - debug channel for the web page: watch variables, log lines, task stacks + CPU (Modules/debug)
 *
 * Pins / DMA (STM32F103):
 *   PA0 TIM2_CH1 strip   -> DMA1_Channel5 (TIM2_CH1 request)
 *   PA1 TIM2_CH2 matrix  -> DMA1_Channel2 (TIM2_UP request; DMA1_Channel7 is USART2_TX)
 *   PB8 TIM4_CH3 buzzer  -> DMA1_Channel1 (TIM4_CH1 compare request)
 *   PA2 / PA3 USART2     -> DMA1_Channel7 TX / DMA1_Channel6 RX
 *   PA4 ADC1_IN4         -> sampled in SysTick
 * USART1_RX (Channel5) / I2C1_RX (Channel7) DMA from CubeMX must not be started.
 */

#pragma once

#include <cstdint>

#define STRIP_LEDS  100U  // LED strip around the car
#define MATRIX_W    32U   // WS2812 display: 2 tiles of 32 x 8, wiring order is handled on the Pi
#define MATRIX_H    16U
#define MATRIX_LEDS (MATRIX_W * MATRIX_H)

namespace MainTask
{

/** The Pi link task (static, created in StartApplication()) */
void piLinkTask(void *parameter);

/** Register the robot's watch variables for the web page (robot_debug.cpp), called by piLinkTask */
void registerRobotDebug();

}  // namespace MainTask
