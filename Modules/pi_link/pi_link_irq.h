/*
 * C entries for the Pi link interrupts, called from stm32f1xx_it.c.
 */

#ifndef PI_LINK_IRQ_H
#define PI_LINK_IRQ_H

#ifdef __cplusplus
extern "C" {
#endif

/** DMA1_Channel1: audio (paced by TIM4_CH1, writes TIM4_CCR3) transfer complete */
void PiLink_AudioDmaIrq(void);
/** DMA1_Channel6: USART2_RX */
void PiLink_RxDmaIrq(void);
/** DMA1_Channel7: USART2_TX */
void PiLink_TxDmaIrq(void);
/** USART2 (software pended: credit) */
void PiLink_UartIrq(void);

#ifdef __cplusplus
}
#endif

#endif /* PI_LINK_IRQ_H */
