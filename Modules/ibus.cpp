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

#define IBUS_SERVO_FRAME_LEN    32U
#define IBUS_SENS_MAX_LEN       8U
#define IBUS_GAP_MS             2U    /* inter-byte gap that restarts a frame */
#define IBUS_LINK_TIMEOUT_MS    100U

#define IBUS_CMD_DISCOVER       0x80U
#define IBUS_CMD_TYPE           0x90U
#define IBUS_CMD_MEASURE        0xA0U

#define USART_SR_ERRORS         (USART_SR_ORE | USART_SR_FE | USART_SR_NE)

/* Sensor type of address 1, 2, 3 */
static const uint8_t sensor_type[IBUS_SENSOR_COUNT] =
{
  IBUS_SENS_TYPE_EXTV,
  IBUS_SENS_TYPE_TEMP,
  IBUS_SENS_TYPE_RPM,
};

static USART_TypeDef *servo_usart;
static USART_TypeDef *sens_usart;

static uint8_t  servo_buf[IBUS_SERVO_FRAME_LEN];
static uint8_t  servo_idx;
static uint32_t servo_byte_tick;

static uint8_t  sens_rx[IBUS_SENS_MAX_LEN];
static uint8_t  sens_rx_idx;
static uint32_t sens_byte_tick;
static uint8_t  sens_tx[IBUS_SENS_MAX_LEN];
static uint8_t  sens_tx_len;
static uint8_t  sens_tx_idx;

static IBUSData ibus_data_global;

static uint16_t IBUS_Checksum(const uint8_t *buf, uint8_t len)
{
  uint16_t sum = 0xFFFFU;
  for (uint8_t i = 0; i < len; i++)
  {
    sum -= buf[i];
  }
  return sum;
}

static uint8_t IBUS_ChecksumOk(const uint8_t *buf, uint8_t len)
{
  uint16_t rx = (uint16_t)buf[len - 2U] | ((uint16_t)buf[len - 1U] << 8);
  return (uint8_t)(IBUS_Checksum(buf, len - 2U) == rx);
}

void Modules::IBUSDecoder::Init(UART_HandleTypeDef *servo_uart, UART_HandleTypeDef *sens_uart)
{
  this->ibus_data = &ibus_data_global;   /* () zero-initialises the counters */
  this->servo = servo_uart;
  this->sens = sens_uart;

  servo_usart = servo_uart->Instance;
  sens_usart  = sens_uart->Instance;

  /* SERVO port is receive only */
  HAL_HalfDuplex_EnableReceiver(servo_uart);
  /* SENS port: TE stays on (the pin is released while idle), RE is
     dropped while we transmit so we don't receive our own echo */
  SET_BIT(sens_usart->CR1, USART_CR1_TE | USART_CR1_RE);

  /* Flush anything pending */
  (void)servo_usart->SR; (void)servo_usart->DR;
  (void)sens_usart->SR;  (void)sens_usart->DR;

  SET_BIT(servo_usart->CR1, USART_CR1_RXNEIE);
  SET_BIT(sens_usart->CR1, USART_CR1_RXNEIE);

  HAL_NVIC_SetPriority(USART3_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(USART3_IRQn);
  HAL_NVIC_SetPriority(USART1_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(USART1_IRQn);
}

Modules::IBUSDecoder& Modules::IBUSDecoder::GetInstance()
{
  static IBUSDecoder ibus_decoder;
  return ibus_decoder;
}

/* Call periodically from the main loop */
void Modules::IBUSDecoder::CheckStatus() const
{
  this->ibus_data->servo_link =
    (this->ibus_data->servo_frames != 0U) &&
    ((HAL_GetTick() - this->ibus_data->servo_last_tick) < IBUS_LINK_TIMEOUT_MS);
}

/* ---------------------------------------------------------------- SERVO -- */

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

  if (!IBUS_ChecksumOk(servo_buf, IBUS_SERVO_FRAME_LEN))
  {
    ibus_data->servo_bad_checksum++;
    return;
  }

  for (uint8_t i = 0; i < IBUS_CHANNELS; i++)
  {
    /* upper nibble is used for channels 15..18 by newer firmware */
    ibus_data->channel[i] = ((uint16_t)servo_buf[2U + 2U * i] |
                           ((uint16_t)servo_buf[3U + 2U * i] << 8)) & 0x0FFFU;
  }
  ibus_data->servo_frames++;
  ibus_data->servo_last_tick = now;
}

void Modules::IBUSDecoder::Servo_IRQHandler() const
{
  uint32_t sr = servo_usart->SR;
  if (sr & (USART_SR_RXNE | USART_SR_ERRORS))
  {
    const auto b = static_cast<uint8_t>(servo_usart->DR);   /* SR then DR read clears errors */
    if (sr & USART_SR_ERRORS)
    {
      this->ibus_data->servo_uart_errors++;
      servo_idx = 0;
      return;
    }
    IBUS_ServoByte(b, this->ibus_data);
  }
}

/* ----------------------------------------------------------------- SENS -- */

static void IBUS_SensSend(const uint8_t len, IBUSData *ibus_data)
{
  uint16_t chk = IBUS_Checksum(sens_tx, len - 2U);
  sens_tx[len - 2U] = (uint8_t)(chk & 0xFFU);
  sens_tx[len - 1U] = (uint8_t)(chk >> 8);
  sens_tx_len = len;
  sens_tx_idx = 0;

  CLEAR_BIT(sens_usart->CR1, USART_CR1_RE | USART_CR1_RXNEIE);
  SET_BIT(sens_usart->CR1, USART_CR1_TXEIE);
  ibus_data->sens_replies++;
}

static void IBUS_SensRequest(IBUSData *ibus_data)
{
  uint8_t cmd  = sens_rx[1] & 0xF0U;
  uint8_t addr = sens_rx[1] & 0x0FU;

  ibus_data->sens_polls++;
  ibus_data->sens_last_cmd = sens_rx[1];

  /* Address 0 is the receiver's own voltage sensor */
  if (addr == 0U || addr > IBUS_SENSOR_COUNT)
  {
    return;
  }

  sens_tx[1] = sens_rx[1];
  switch (cmd)
  {
    case IBUS_CMD_DISCOVER:
      ibus_data->sens_discovered |= (uint16_t)(1U << addr);
      sens_tx[0] = 0x04U;
      IBUS_SensSend(4U, ibus_data);
      break;

    case IBUS_CMD_TYPE:
      sens_tx[0] = 0x06U;
      sens_tx[2] = sensor_type[addr - 1U];
      sens_tx[3] = 0x02U;
      IBUS_SensSend(6U, ibus_data);
      break;

    case IBUS_CMD_MEASURE:
    {
      uint16_t v = ibus_data->sensor_value[addr - 1U];
      sens_tx[0] = 0x06U;
      sens_tx[2] = (uint8_t)(v & 0xFFU);
      sens_tx[3] = (uint8_t)(v >> 8);
      IBUS_SensSend(6U, ibus_data);
      break;
    }

    default:
      break;
  }
}

static void IBUS_SensByte(uint8_t b, IBUSData *ibus_data)
{
  uint32_t now = HAL_GetTick();
  if ((now - sens_byte_tick) >= IBUS_GAP_MS)
  {
    sens_rx_idx = 0;
  }
  sens_byte_tick = now;

  /* first byte is the message length */
  if (sens_rx_idx == 0U && (b < 4U || b > IBUS_SENS_MAX_LEN))
  {
    return;
  }

  sens_rx[sens_rx_idx++] = b;
  if (sens_rx_idx < sens_rx[0])
  {
    return;
  }
  sens_rx_idx = 0;

  if (!IBUS_ChecksumOk(sens_rx, sens_rx[0]))
  {
    ibus_data->sens_bad_checksum++;
    return;
  }
  IBUS_SensRequest(ibus_data);
}

void Modules::IBUSDecoder::Sens_IRQHandler() const
{
  uint32_t sr  = sens_usart->SR;
  uint32_t cr1 = sens_usart->CR1;

  if ((cr1 & USART_CR1_RXNEIE) && (sr & (USART_SR_RXNE | USART_SR_ERRORS)))
  {
    uint8_t b = (uint8_t)sens_usart->DR;
    if (sr & USART_SR_ERRORS)
    {
      this->ibus_data->sens_uart_errors++;
      sens_rx_idx = 0;
    }
    else
    {
      IBUS_SensByte(b, this->ibus_data);
    }
  }

  if ((cr1 & USART_CR1_TXEIE) && (sr & USART_SR_TXE))
  {
    if (sens_tx_idx < sens_tx_len)
    {
      sens_usart->DR = sens_tx[sens_tx_idx++];
    }
    else
    {
      CLEAR_BIT(sens_usart->CR1, USART_CR1_TXEIE);
      SET_BIT(sens_usart->CR1, USART_CR1_TCIE);
    }
  }

  if ((cr1 & USART_CR1_TCIE) && (sr & USART_SR_TC))
  {
    /* last stop bit is out: release the line and listen again */
    CLEAR_BIT(sens_usart->CR1, USART_CR1_TCIE);
    (void)sens_usart->SR;
    (void)sens_usart->DR;
    SET_BIT(sens_usart->CR1, USART_CR1_RE | USART_CR1_RXNEIE);
  }
}

extern "C" {
  void IBUS_Init(UART_HandleTypeDef *servo_uart, UART_HandleTypeDef *sens_uart)
  {
    Modules::IBUSDecoder::GetInstance().Init(servo_uart, sens_uart);
  }

  void IBUS_Sens_IRQHandler()
  {
    Modules::IBUSDecoder::GetInstance().Sens_IRQHandler();
  }

  void IBUS_Servo_IRQHandler(void)
  {
    Modules::IBUSDecoder::GetInstance().Servo_IRQHandler();
  }

  void IBUS_CheckStatus(void)
  {
    Modules::IBUSDecoder::GetInstance().CheckStatus();
  }

  IBUSData* IBUS_GetData()
  {
    return Modules::IBUSDecoder::GetInstance().ibus_data;
  }
}
