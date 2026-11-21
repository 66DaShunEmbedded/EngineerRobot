/*
 * LED strip effects, rendered on the MCU from a small configuration sent by the Pi
 * (PL_CMD_STRIP_GLOBAL / PL_CMD_STRIP_SEGMENT, see pi_link_protocol.h). The strip keeps running with
 * the last configuration when the Pi or the link is gone.
 *
 * Up to PL_STRIP_MAX_SEGMENTS segments (LED ranges, later ones drawn over earlier ones), each with its
 * own mode, colors, speed, parameter and brightness. LEDs outside every segment stay dark.
 * Integer math only, ~50 cycles per LED.
 */

#pragma once

#include <cstdint>

#include "pi_link/pi_link_protocol.h"
#include "ws2812/ws2812_color.hpp"

namespace MainTask
{

class StripEffects
{
   public:
    explicit StripEffects(uint16_t led_count);

    /** @return false if the payload is invalid */
    bool SetGlobal(const PlStripGlobal &cfg);
    bool SetSegment(const PlStripSegment &cfg);

    /** Render every LED into `px` (Count() entries), animations advanced by dt_ms */
    void Render(Hardware::Rgb *px, uint32_t dt_ms);

    uint16_t Count() const { return count; }
    uint8_t Brightness() const { return global.brightness; }
    /** Something moves: render + send every frame */
    bool Animated() const;
    /** Configuration changed since the last ClearDirty() */
    bool Dirty() const { return dirty; }
    void ClearDirty() { dirty = false; }
    /** CRC-16/CCITT-FALSE over the global + the active segment payloads (INFO.strip_crc) */
    uint16_t Crc() const { return crc; }

   private:
    Hardware::Rgb Shade(uint32_t seg_index, uint32_t pos, uint32_t len) const;
    void UpdateCrc();

    uint16_t count;
    PlStripGlobal global{};
    PlStripSegment seg[PL_STRIP_MAX_SEGMENTS]{};
    uint32_t phase[PL_STRIP_MAX_SEGMENTS] = {};  // 65536 = one cycle, high half counts cycles
    uint32_t frac[PL_STRIP_MAX_SEGMENTS]  = {};
    uint16_t crc                          = 0U;
    bool dirty                            = true;
};

}  // namespace MainTask
