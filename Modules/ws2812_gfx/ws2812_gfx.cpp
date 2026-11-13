#include "ws2812_gfx.hpp"

namespace Hardware
{

Ws2812Gfx::Ws2812Gfx(Ws2812Matrix &init_matrix)
    : Adafruit_GFX(static_cast<int16_t>(init_matrix.Width()), static_cast<int16_t>(init_matrix.Height())),
      matrix(init_matrix)
{
}

bool Ws2812Gfx::MapToMatrix(int16_t &x, int16_t &y) const
{
    if (x < 0 || y < 0 || x >= width() || y >= height())
        return false;

    // WIDTH / HEIGHT: physical size, width() / height(): size after rotation
    int16_t t = 0;
    switch (getRotation())
    {
        case 1:
            t = x;
            x = static_cast<int16_t>(WIDTH - 1 - y);
            y = t;
            break;
        case 2:
            x = static_cast<int16_t>(WIDTH - 1 - x);
            y = static_cast<int16_t>(HEIGHT - 1 - y);
            break;
        case 3:
            t = x;
            x = y;
            y = static_cast<int16_t>(HEIGHT - 1 - t);
            break;
        default:
            break;
    }
    return true;
}

Rgb Ws2812Gfx::ToRgb(uint16_t color565)
{
    const uint8_t r = static_cast<uint8_t>((color565 >> 11) & 0x1FU);
    const uint8_t g = static_cast<uint8_t>((color565 >> 5) & 0x3FU);
    const uint8_t b = static_cast<uint8_t>(color565 & 0x1FU);
    return Rgb{static_cast<uint8_t>((r << 3) | (r >> 2)),
               static_cast<uint8_t>((g << 2) | (g >> 4)),
               static_cast<uint8_t>((b << 3) | (b >> 2))};
}

void Ws2812Gfx::drawPixel(int16_t x, int16_t y, uint16_t color) { DrawPixelRgb(x, y, ToRgb(color)); }

void Ws2812Gfx::DrawPixelRgb(int16_t x, int16_t y, Rgb color)
{
    if (MapToMatrix(x, y))
        matrix.SetPixel(static_cast<uint16_t>(x), static_cast<uint16_t>(y), color);
}

void Ws2812Gfx::fillScreen(uint16_t color) { matrix.Fill(ToRgb(color)); }

}  // namespace Hardware
