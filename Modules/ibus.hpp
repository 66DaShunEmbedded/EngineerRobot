/**
  ******************************************************************************
  * @file    ibus.hpp
  * @brief   FlySky iBUS driver: SERVO port (RC channels in) and
  *          SENS port (telemetry sensors out), both on half-duplex UARTs.
  ******************************************************************************
  */
#ifndef IBUS_HPP
#define IBUS_HPP

#include "main.h"
#include "ibus_types.h"

namespace Modules
{
  class IBUSDecoder
  {
    public:
      IBUSDecoder() = default;

      IBUSData *ibus_data;
      UART_HandleTypeDef *servo;
      UART_HandleTypeDef *sens;
      static IBUSDecoder& GetInstance();
      void Init(UART_HandleTypeDef *servo_uart, UART_HandleTypeDef *sens_uart);
      void CheckStatus() const;
      void Servo_IRQHandler() const;
      void Sens_IRQHandler() const;
  };
}

#endif /* IBUS_HPP */
