/*
 * Adafruit GFX on a WS2812 matrix (layer 2).
 *
 * Gives the matrix the whole Adafruit_GFX API: lines, rectangles, circles, triangles,
 * bitmaps, the built-in 5x7 font and GFX fonts, print(), setRotation().
 * Colors are RGB565 as in all Adafruit_GFX displays, use Ws2812Gfx::Color(r, g, b).
 *
 * Drawing only changes the pixel buffer; call Show() to send it.
 * Do not use GFXcanvas1/8/16 from Adafruit GFX: they allocate with malloc.
 */

#pragma once

#include "Adafruit_GFX.h"
#include "ws2812/ws2812_matrix.hpp"

namespace Hardware
{

class Ws2812Gfx : public Adafruit_GFX
{
   public:
    explicit Ws2812Gfx(Ws2812Matrix &init_matrix);

    void drawPixel(int16_t x, int16_t y, uint16_t color) override;
    void fillScreen(uint16_t color) override;

    /** Full 24 bit color pixel, same coordinates / rotation as drawPixel() */
    void DrawPixelRgb(int16_t x, int16_t y, Rgb color);

    bool Show() { return matrix.Show(); }
    void ShowBlocking() { matrix.ShowBlocking(); }
    bool IsBusy() const { return matrix.IsBusy(); }

    static constexpr uint16_t Color(uint8_t r, uint8_t g, uint8_t b)
    {
        return static_cast<uint16_t>(((r & 0xF8U) << 8) | ((g & 0xFCU) << 3) | (b >> 3));
    }
    static Rgb ToRgb(uint16_t color565);

   private:
    /** Rotated (x, y) -> physical matrix coordinates. @return false if outside */
    bool MapToMatrix(int16_t &x, int16_t &y) const;

    Ws2812Matrix &matrix;
};

}  // namespace Hardware
