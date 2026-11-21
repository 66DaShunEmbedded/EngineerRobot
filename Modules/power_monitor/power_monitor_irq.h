/*
 * C entry for the power monitor sampling, called from SysTick_Handler in stm32f1xx_it.c.
 */

#ifndef POWER_MONITOR_IRQ_H
#define POWER_MONITOR_IRQ_H

#ifdef __cplusplus
extern "C" {
#endif

/** Sample the input voltage, every 1 ms (does nothing before PowerMonitor::Init()) */
void PowerMonitor_Tick(void);

#ifdef __cplusplus
}
#endif

#endif /* POWER_MONITOR_IRQ_H */
