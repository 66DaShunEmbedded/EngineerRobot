//
// Created by lhhlu on 17/10/2026.
//

#ifndef ER_IBUS_H
#define ER_IBUS_H

#include "main.h"
#include "ibus_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void IBUS_Init(UART_HandleTypeDef *servo_uart, UART_HandleTypeDef *sens_uart);
void IBUS_CheckStatus(void);
void IBUS_Servo_IRQHandler(void);
void IBUS_Sens_IRQHandler(void);
IBUSData *IBUS_GetData(void);

#ifdef __cplusplus
}   /* extern "C" */
#endif

#endif //ER_IBUS_H
