/*
 * C entry for routing a DMA1 channel IRQ to the WS2812 driver.
 * Only needed when WS2812_OWN_DMA1_CHx_IRQ is 0, e.g. in stm32f1xx_it.c:
 *
 *   void DMA1_Channel5_IRQHandler(void)
 *   {
 *       Ws2812_DmaIrqHandler(5);
 *   }
 */

#ifndef WS2812_IRQ_H
#define WS2812_IRQ_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @param dma_channel DMA1 channel number 1..7 */
void Ws2812_DmaIrqHandler(uint8_t dma_channel);

#ifdef __cplusplus
}
#endif

#endif /* WS2812_IRQ_H */
