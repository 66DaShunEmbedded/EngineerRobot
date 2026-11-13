//
// Created by lhhlu on 13/11/2026.
//

#include "showoff.hpp"

#include "FreeRTOS.h"
#include "task.h"
#include "tim.h"

namespace ShowOff
{
namespace
{
// Static storage: the pixel / DMA buffers are far larger than the task stack, and the
// DMA IRQ keeps pointers to the strips for the whole run time.
LedStringManager led_string_manager;
LedMatrixManager led_matrix_manager;
}  // namespace

void ShowOffTaskEntry(void* parms)
{
    (void)parms;

    const bool string_ok = led_string_manager.Init();
    const bool matrix_ok = led_matrix_manager.Init();

    uint32_t frame  = 0U;
    TickType_t wake = xTaskGetTickCount();

    while (true)
    {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS));

        if (string_ok)
            led_string_manager.LedTick(frame);
        if (matrix_ok)
            led_matrix_manager.MatrixTick(frame);

        frame++;
    }
}

LedStringManager::LedStringManager()
    : strip({.tim        = &htim2,
             .channel    = TIM_CHANNEL_1,  // PA0
             .pixels     = this->pixels,
             .count      = STRING_LEDS,
             .brightness = TEST_BRIGHTNESS})
{
}

bool LedStringManager::Init()
{
    if (!this->strip.Init())
        return false;
    this->strip.Clear();
    this->strip.ShowBlocking();
    return true;
}

void LedStringManager::LedTick(const uint32_t frame)
{
    if (this->strip.IsBusy())
    {
        return;
    }
    this->strip.Fill(Hardware::Hsv(static_cast<uint16_t>(frame * 2U), 255U, 96U));
    this->strip.Show();
}

LedMatrixManager::LedMatrixManager()
    : strip({
          .tim        = &htim2,
          .channel    = TIM_CHANNEL_2,  // PA1
          .pixels     = this->pixels,
          .count      = MATRIX_LEDS,
          .brightness = TEST_BRIGHTNESS,
      }),
      matrix({
          .strip       = &this->strip,
          .tile_width  = TILE_W,
          .tile_height = TILE_H,
          .tiles_x     = TILES_X,
          .tiles_y     = TILES_Y,
          .wiring      = MATRIX_WIRING,
          .lines       = MATRIX_LINES,
      }),
      gfx(this->matrix)
{
}

bool LedMatrixManager::Init()
{
    if (!this->strip.Init())
        return false;
    if (!this->matrix.Init())
        return false;
    this->strip.Clear();
    this->strip.ShowBlocking();
    return true;
}

namespace
{
uint16_t Gfx565(Hardware::Rgb c) { return Hardware::Ws2812Gfx::Color(c.r, c.g, c.b); }
}  // namespace

void LedMatrixManager::MatrixTick(const uint32_t frame)
{
    if (this->strip.IsBusy())
        return;

    const uint32_t text_w = (sizeof(SCROLL_TEXT) - 1U) * 6U;  // 5x7 font, 6 px per char
    const uint32_t span   = static_cast<uint32_t>(gfx.width()) + text_w + 1U;
    const int16_t offset  = static_cast<int16_t>((frame / 3U) % span);  // ~17 px per second, repeats

    gfx.fillScreen(0);
    gfx.setTextWrap(false);
    gfx.setTextSize(1);
    gfx.setTextColor(Gfx565(Hardware::Hsv(static_cast<uint16_t>(frame * 3U), 255U, 255U)));
    gfx.setCursor(static_cast<int16_t>(gfx.width() - offset), static_cast<int16_t>((gfx.height() - 7) / 2));
    gfx.print(SCROLL_TEXT);
    this->matrix.Show();
}
}  // namespace ShowOff
