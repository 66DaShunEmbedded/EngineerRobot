#pragma once

#include <cstdint>

namespace Hardware
{

struct Rgb
{
    uint8_t r = 0U;
    uint8_t g = 0U;
    uint8_t b = 0U;
};

/**
 * HSV -> RGB (integer only).
 * @param h hue 0..359 (wrapped), @param s saturation 0..255, @param v value 0..255
 */
inline Rgb Hsv(uint16_t h, uint8_t s, uint8_t v)
{
    h %= 360U;
    const uint8_t region = static_cast<uint8_t>(h / 60U);
    const uint16_t rem   = static_cast<uint16_t>((h % 60U) * 255U / 60U);

    const uint8_t p = static_cast<uint8_t>((v * (255U - s)) / 255U);
    const uint8_t q = static_cast<uint8_t>((v * (255U - (s * rem) / 255U)) / 255U);
    const uint8_t t = static_cast<uint8_t>((v * (255U - (s * (255U - rem)) / 255U)) / 255U);

    switch (region)
    {
        case 0:
            return {v, t, p};
        case 1:
            return {q, v, p};
        case 2:
            return {p, v, t};
        case 3:
            return {p, q, v};
        case 4:
            return {t, p, v};
        default:
            return {v, p, q};
    }
}

}  // namespace Hardware
