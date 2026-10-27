/**
 ******************************************************************************
 * @file    ibus.c
 * @brief   FlySky iBUS driver.
 *
 *  SERVO port: receiver streams a 32-byte frame every ~7 ms
 *    [0x20][0x40][ch1 L][ch1 H] ... [ch14 L][ch14 H][chk L][chk H]
 *
 *  SENS port: receiver is the master and polls sensor addresses 1..15
 *    request : [0x04][cmd|addr][chk L][chk H]
 *    discover: 0x80 -> echo                    [0x04][0x8n][chk]
 *    type    : 0x90 -> [0x06][0x9n][type][0x02][chk]
 *    measure : 0xA0 -> [0x06][0xAn][val L][val H][chk]
 *
 *  chk = 0xFFFF - sum of all preceding bytes, little endian.
 *
 *  Both UARTs are in half-duplex mode. The byte handling is done directly on
 *  the registers in the IRQ, which keeps up with 115200 baud at 8 MHz HSI.
 ******************************************************************************
 */
#include "ibus.hpp"

static USART_TypeDef *servo_usart;
static uint8_t servo_buf[IBUS_SERVO_FRAME_LEN];
static uint8_t servo_idx;
static uint32_t servo_byte_tick;

static IBUSData ibus_data_global;

bool IBUS_Checksum(const uint8_t *buf, uint8_t len)
{
    uint16_t sum = 0xFFFFU;
    for (uint8_t i = 0; i < len; i++)
    {
        sum -= buf[i];
    }
    uint16_t rx = (uint16_t)buf[len - 2U] | ((uint16_t)buf[len - 1U] << 8);
    return (sum == rx);
}

void Modules::IBUSDecoder::Init(UART_HandleTypeDef *servo_uart)
{
    ibus_data   = &ibus_data_global; /* () zero-initialises the counters */
    servo       = servo_uart;
    servo_usart = servo_uart->Instance;

    /* SERVO port is receive only */
    HAL_HalfDuplex_EnableReceiver(servo_uart);

    SET_BIT(servo_usart->CR1, USART_CR1_RXNEIE);

    HAL_NVIC_SetPriority(USART3_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(USART3_IRQn);
}

/* Call periodically from the main loop */
void Modules::IBUSDecoder::CheckStatus()
{
    ibus_data->servo_link =
        (ibus_data->servo_frames != 0U) && ((HAL_GetTick() - ibus_data->servo_last_tick) < IBUS_LINK_TIMEOUT_MS);
}

static void IBUS_ServoByte(const uint8_t b, IBUSData *ibus_data)
{
    uint32_t now = HAL_GetTick();
    if ((now - servo_byte_tick) >= IBUS_GAP_MS)
    {
        servo_idx = 0;
    }
    servo_byte_tick = now;

    if ((servo_idx == 0U && b != 0x20U) || (servo_idx == 1U && b != 0x40U))
    {
        servo_idx = 0;
        return;
    }

    servo_buf[servo_idx++] = b;
    if (servo_idx < IBUS_SERVO_FRAME_LEN)
    {
        return;
    }
    servo_idx = 0;

    if (!IBUS_Checksum(servo_buf, IBUS_SERVO_FRAME_LEN))
    {
        ibus_data->servo_bad_checksum++;
        return;
    }

    for (uint8_t i = 0; i < IBUS_CHANNELS; i++)
    {
        /* upper nibble is used for channels 15..18 by newer firmware */
        ibus_data->channel[i] = ((uint16_t)servo_buf[2U + 2U * i] | ((uint16_t)servo_buf[3U + 2U * i] << 8)) & 0x0FFFU;
    }
    ibus_data->servo_frames++;
    ibus_data->servo_last_tick = now;
}

void Modules::IBUSDecoder::Servo_IRQHandler()
{
    uint32_t sr = servo_usart->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ERRORS))
    {
        const auto b = static_cast<uint8_t>(servo_usart->DR); /* SR then DR read clears errors */
        if (sr & USART_SR_ERRORS)
        {
            ibus_data->servo_uart_errors++;
            servo_idx = 0;
            return;
        }
        IBUS_ServoByte(b, ibus_data);
    }
}

extern "C"
{
    void IBUS_Init(UART_HandleTypeDef *servo_uart, UART_HandleTypeDef *sens_uart)
    {
        Modules::IBUSDecoder::GetInstance().Init(servo_uart);
    }

    void IBUS_Servo_IRQHandler(void) { Modules::IBUSDecoder::GetInstance().Servo_IRQHandler(); }
    void IBUS_CheckStatus(void) { Modules::IBUSDecoder::GetInstance().CheckStatus(); }
    IBUSData *IBUS_GetData() { return Modules::IBUSDecoder::GetInstance().ibus_data; }
}
