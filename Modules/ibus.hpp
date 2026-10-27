/**
 ******************************************************************************
 * @file    ibus.hpp
 * @brief   FlySky iBUS driver: SERVO port (RC channels in) and
 *          SENS port (telemetry sensors out), both on half-duplex UARTs.
 ******************************************************************************
 */
#pragma once

#include "usart.h"

#define IBUS_SERVO_FRAME_LEN 32U
#define IBUS_SENS_MAX_LEN    8U
#define IBUS_GAP_MS          2U /* inter-byte gap that restarts a frame */
#define IBUS_LINK_TIMEOUT_MS 100U

#define IBUS_CMD_DISCOVER 0x80U
#define IBUS_CMD_TYPE     0x90U
#define IBUS_CMD_MEASURE  0xA0U

#define USART_SR_ERRORS (USART_SR_ORE | USART_SR_FE | USART_SR_NE)
#define IBUS_CHANNELS   14U

typedef struct __attribute__((packed))
{
    uint8_t header_len;  // Byte 0: 固定 0x20
    uint8_t header_cmd;  // Byte 1: 固定 0x40
    uint16_t ch[14];     // Byte 2~29: 14个通道 (STM32小端序，天然匹配!)
    uint16_t checksum;   // Byte 30~31: 校验和
} IBUSFrame;

typedef struct
{
    /* SERVO port: channels received from the receiver */
    uint16_t channel[IBUS_CHANNELS]; /* typically 1000..2000 */
    uint8_t servo_link;              /* 1 = valid frames arriving */
    uint32_t servo_frames;           /* good frames */
    uint32_t servo_bad_checksum;
    uint32_t servo_uart_errors;
    uint32_t servo_last_tick;
} IBUSData;

namespace Modules
{
class IBUSDecoder
{
   public:
    IBUSDecoder() = default;

    IBUSData *ibus_data;
    UART_HandleTypeDef *servo;
    static IBUSDecoder &GetInstance();
    void Init(UART_HandleTypeDef *servo_uart);
    void CheckStatus();
    void Servo_IRQHandler();
    bool CheckSum(const uint8_t *buf, uint8_t len);
};
}  // namespace Modules
