#include "strip_effects.hpp"

#include <cstring>

namespace MainTask
{

namespace
{

using Hardware::Rgb;

Rgb ToRgb(const uint8_t c[3]) { return Rgb{c[0], c[1], c[2]}; }

/** t = 0: a, t = 255: b */
Rgb Blend(Rgb a, Rgb b, uint32_t t)
{
    const int32_t ti = static_cast<int32_t>(t);
    return Rgb{static_cast<uint8_t>(a.r + ((static_cast<int32_t>(b.r) - a.r) * ti) / 255),
               static_cast<uint8_t>(a.g + ((static_cast<int32_t>(b.g) - a.g) * ti) / 255),
               static_cast<uint8_t>(a.b + ((static_cast<int32_t>(b.b) - a.b) * ti) / 255)};
}

Rgb Scale(Rgb c, uint32_t v)
{
    const uint32_t s = v + 1U;
    return Rgb{static_cast<uint8_t>((c.r * s) >> 8), static_cast<uint8_t>((c.g * s) >> 8),
               static_cast<uint8_t>((c.b * s) >> 8)};
}

/** Triangle wave over one cycle (16 bit phase): 0 -> 255 -> 0 */
uint32_t Tri(uint32_t p16) { return (p16 < 32768U) ? (p16 >> 7) : ((65535U - p16) >> 7); }

uint32_t Hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352DU;
    x ^= x >> 15;
    x *= 0x846CA68BU;
    x ^= x >> 16;
    return x;
}

uint16_t Crc16(uint16_t crc, const uint8_t *data, uint32_t len)
{
    while (len-- != 0U)
    {
        crc = static_cast<uint16_t>(crc ^ (static_cast<uint16_t>(*data++) << 8));
        for (uint32_t i = 0U; i < 8U; i++)
            crc = static_cast<uint16_t>((crc & 0x8000U) != 0U ? ((crc << 1) ^ 0x1021U) : (crc << 1));
    }
    return crc;
}

}  // namespace

StripEffects::StripEffects(uint16_t led_count) : count(led_count)
{
    // Until the Pi sends its configuration: a dim, slow rainbow over the whole strip ("alive")
    global.enabled    = 1U;
    global.brightness = 48U;
    global.seg_count  = 1U;
    seg[0].index      = 0U;
    seg[0].mode       = PL_STRIP_RAINBOW;
    seg[0].start      = 0U;
    seg[0].count      = led_count;
    seg[0].speed      = 24U;
    seg[0].param      = 32U;
    seg[0].brightness = 255U;
    seg[0].c1[0]      = 255U;  // white / black: same as the Pi's default (pi/erlink/strip.py), so the CRCs match
    seg[0].c1[1]      = 255U;
    seg[0].c1[2]      = 255U;
    for (uint32_t i = 0U; i < PL_STRIP_MAX_SEGMENTS; i++)
        seg[i].index = static_cast<uint8_t>(i);
    UpdateCrc();
}

bool StripEffects::SetGlobal(const PlStripGlobal &cfg)
{
    if (cfg.seg_count > PL_STRIP_MAX_SEGMENTS)
        return false;
    if (std::memcmp(&cfg, &global, sizeof(global)) != 0)
    {
        global = cfg;
        dirty  = true;
        UpdateCrc();
    }
    return true;
}

bool StripEffects::SetSegment(const PlStripSegment &cfg)
{
    if (cfg.index >= PL_STRIP_MAX_SEGMENTS || cfg.mode >= PL_STRIP_MODES)
        return false;
    PlStripSegment &s = seg[cfg.index];
    if (std::memcmp(&cfg, &s, sizeof(s)) != 0)
    {
        if (cfg.mode != s.mode)
        {
            phase[cfg.index] = 0U;  // a new effect starts from its beginning; same mode keeps running
            frac[cfg.index]  = 0U;
        }
        s     = cfg;
        dirty = true;
        UpdateCrc();
    }
    return true;
}

void StripEffects::UpdateCrc()
{
    uint16_t c = Crc16(0xFFFFU, reinterpret_cast<const uint8_t *>(&global), sizeof(global));
    for (uint32_t i = 0U; i < global.seg_count && i < PL_STRIP_MAX_SEGMENTS; i++)
        c = Crc16(c, reinterpret_cast<const uint8_t *>(&seg[i]), sizeof(seg[i]));
    crc = c;
}

bool StripEffects::Animated() const
{
    if (global.enabled == 0U)
        return false;
    for (uint32_t i = 0U; i < global.seg_count && i < PL_STRIP_MAX_SEGMENTS; i++)
    {
        const PlStripSegment &s = seg[i];
        if (s.mode != PL_STRIP_OFF && s.mode != PL_STRIP_SOLID && s.speed != 0U && s.count != 0U)
            return true;
    }
    return false;
}

void StripEffects::Render(Hardware::Rgb *px, uint32_t dt_ms)
{
    if (dt_ms > 100U)
        dt_ms = 100U;  // after a stall: no jump
    for (uint32_t i = 0U; i < count; i++)
        px[i] = Rgb{};
    if (global.enabled == 0U)
        return;

    for (uint32_t s = 0U; s < global.seg_count && s < PL_STRIP_MAX_SEGMENTS; s++)
    {
        const PlStripSegment &g = seg[s];
        // speed / 64 cycles per second: 65536 * speed / 64 / 1000 per ms = speed * 1.024 (16.16 fixed point)
        const uint32_t acc = static_cast<uint32_t>(g.speed) * dt_ms * 67109U + frac[s];
        phase[s] += acc >> 16;
        frac[s] = acc & 0xFFFFU;

        if (g.mode == PL_STRIP_OFF || g.count == 0U || g.start >= count)
            continue;
        const uint32_t len    = g.count;
        const bool mirror     = (g.flags & PL_SEGF_MIRROR) != 0U;
        const bool reverse    = (g.flags & PL_SEGF_REVERSE) != 0U;
        const uint32_t eff    = mirror ? (len + 1U) / 2U : len;  // effect length
        const uint32_t end    = (g.start + len < count) ? (g.start + len) : count;
        for (uint32_t i = g.start; i < end; i++)
        {
            uint32_t pos = i - g.start;
            if (mirror && pos >= eff)
                pos = len - 1U - pos;
            if (reverse)
                pos = eff - 1U - pos;
            px[i] = Scale(Shade(s, pos, eff), g.brightness);
        }
    }
}

Hardware::Rgb StripEffects::Shade(uint32_t seg_index, uint32_t pos, uint32_t len) const
{
    const PlStripSegment &g = seg[seg_index];
    const Rgb c1            = ToRgb(g.c1);
    const Rgb c2            = ToRgb(g.c2);
    const uint32_t full     = phase[seg_index];
    const uint32_t p        = full & 0xFFFFU;  // position in the current cycle
    const uint32_t param    = g.param;

    switch (g.mode)
    {
        case PL_STRIP_SOLID:
            return c1;

        case PL_STRIP_BREATHE:
        {
            uint32_t e       = Tri(p);
            e                = (e * e) / 255U;  // ease: longer dark phase, looks like breathing
            const uint32_t t = param + ((255U - param) * e) / 255U;
            return Blend(c2, c1, t);
        }

        case PL_STRIP_RAINBOW:
        {
            // param 32 = one full hue circle over the segment, 0 = whole segment one color
            const uint32_t base = (p * 360U) >> 16;
            const uint32_t off  = (pos * param * 45U) / (4U * len);
            return Hardware::Hsv(static_cast<uint16_t>((base + off) % 360U), 255U, 255U);
        }

        case PL_STRIP_CHASE:
        {
            const uint32_t head = (p * len) >> 16;
            const uint32_t tail = (param != 0U) ? param : 1U;
            const uint32_t d    = (head + len - pos) % len;  // distance behind the head
            if (d >= tail)
                return c2;
            return Blend(c2, c1, (255U * (tail - d)) / tail);
        }

        case PL_STRIP_BLINK:
            return (p < 32768U) ? c1 : c2;

        case PL_STRIP_GRADIENT:
        {
            if (g.speed == 0U)
                return Blend(c1, c2, (len > 1U) ? (pos * 255U) / (len - 1U) : 0U);
            return Blend(c1, c2, Tri((((pos << 16) / len) + p) & 0xFFFFU));
        }

        case PL_STRIP_THEATER:
        {
            const uint32_t spacing = (param < 2U) ? 2U : param;
            const uint32_t shift   = (p * spacing) >> 16;
            return ((pos + spacing - shift) % spacing == 0U) ? c1 : c2;
        }

        case PL_STRIP_TWINKLE:
        {
            // Stateless: every LED has its own phase offset, and fires in a cycle with probability param / 256
            const uint32_t h     = Hash32(pos * 0x9E3779B9U + seg_index * 0x85EBCA6BU + 1U);
            const uint32_t local = full + (h & 0xFFFFU);
            const uint32_t lp    = local & 0xFFFFU;
            const uint32_t r     = Hash32(h ^ ((local >> 16) * 0x27D4EB2FU));
            const uint32_t dens  = (param != 0U) ? param : 1U;
            if ((r & 0xFFU) >= dens || lp >= 0x4000U)
                return c2;
            return Blend(c2, c1, 255U - (lp >> 6));  // flash, then fade over a quarter cycle
        }

        case PL_STRIP_SCANNER:
        {
            const uint32_t head = (Tri(p) * (len - 1U)) / 255U;
            const uint32_t tail = (param != 0U) ? param : 1U;
            const uint32_t d    = (pos > head) ? (pos - head) : (head - pos);
            if (d >= tail)
                return c2;
            uint32_t t = (255U * (tail - d)) / tail;
            t          = (t * t) / 255U;
            return Blend(c2, c1, t);
        }

        default:
            return Rgb{};
    }
}

}  // namespace MainTask
