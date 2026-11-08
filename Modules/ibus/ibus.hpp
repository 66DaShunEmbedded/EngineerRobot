/**
 ******************************************************************************
 * @file    ibus.hpp
 * @brief   FlySky iBUS driver: SERVO port (RC channels in) and
 *          SENS port (telemetry sensors out), both on half-duplex UARTs.
 ******************************************************************************
 */
#pragma once

#include "clock/clock.hpp"
#include "usart.h"

#ifndef MODULES_IBUS_HPP
#define MODULES_IBUS_HPP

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
    uint8_t header_len;
    uint8_t header_cmd;
    uint16_t ch[14];
    uint16_t checksum;
} IbusFrame;

namespace Hardware
{
enum STATE
{
    INIT,
    OK,
    DISCONNECTED
};

class IBUSDecoder
{
   private:
    Hardware::Clock clock;
    void decodeByte(uint8_t byte);

   public:
    STATE current_state = INIT;
    uint16_t channels[IBUS_CHANNELS];

    IBUSDecoder(UART_HandleTypeDef *servo_uart) : servo(servo_uart) {};
    inline void SetCurrentState(STATE state) { current_state = state; }

    IbusFrame *ibus_data;
    UART_HandleTypeDef *servo;

    void Init();
    void DecodeDMA(uint16_t rx_size);
    void update();
    void restartDMA();

    STATE updateConnectStatus();
};
}  // namespace Hardware

#endif  // MODULES_IBUS_HPP
