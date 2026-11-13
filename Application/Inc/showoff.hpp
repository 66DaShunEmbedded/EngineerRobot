//
// Created by lhhlu on 13/11/2026.
//

#pragma once

#include "ws2812/ws2812_matrix.hpp"
#include "ws2812_gfx.hpp"

#define STRING_LEDS        100U
#define TILE_W             32U
#define TILE_H             8U
#define TILES_X            1U
#define TILES_Y            2U
#define MATRIX_WIRING      Hardware::Ws2812Matrix::TileWiring::Rows
#define MATRIX_LINES       Hardware::Ws2812Matrix::LineOrder::Progressive  // or ::Serpentine
#define TEST_BRIGHTNESS    250U  // keep current low while testing (60 mA per LED at full white)
#define FRAME_MS           20U
#define SCROLL_TEXT        "A"

#define MATRIX_LEDS        (TILE_W * TILE_H * TILES_X * TILES_Y)

/*
 * Pins / DMA (see Modules/ws2812/ws2812_strip.hpp):
 *   PA0 TIM2_CH1 -> DMA1_Channel5  LED string
 *   PA1 TIM2_CH2 -> DMA1_Channel7  LED matrix
 * DMA1_Channel5 / 7 are also assigned to USART1_RX / I2C1_RX in CubeMX. Their IRQ handlers in
 * stm32f1xx_it.c forward to the WS2812 driver, so do not start USART1 RX DMA or I2C1 RX DMA.
 */

namespace ShowOff
{
void ShowOffTaskEntry(void* parms);

class LedStringManager
{
   public:
    LedStringManager();
    /** Configure timer + DMA and blank the string. @return false on bad config */
    bool Init();
    void LedTick(uint32_t frame);
    uint32_t UnderrunCount() const { return strip.UnderrunCount(); }

   private:
    Hardware::Rgb pixels[STRING_LEDS] = {};
    Hardware::Ws2812Strip strip;
};

class LedMatrixManager
{
   public:
    LedMatrixManager();
    /** Configure timer + DMA and blank the matrix. @return false on bad config */
    bool Init();
    void MatrixTick(uint32_t frame);
    uint32_t UnderrunCount() const { return strip.UnderrunCount(); }

   private:
    Hardware::Rgb pixels[MATRIX_LEDS] = {};
    Hardware::Ws2812Strip strip;
    Hardware::Ws2812Matrix matrix;
    Hardware::Ws2812Gfx gfx;
};

class BuzzerManager
{
};

class ServoManager
{
};
}  // namespace ShowOff
