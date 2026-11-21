"""
LED strip configuration (rendered on the MCU, see Application/Inc/strip_effects.hpp).

JSON form (API / state file):
  {"enabled": true, "brightness": 48,
   "segments": [{"start": 0, "count": 100, "mode": "rainbow", "speed": 24, "param": 32,
                 "brightness": 255, "color": "#ffffff", "color2": "#000000",
                 "reverse": false, "mirror": false}]}

modes   : off solid breathe rainbow chase blink gradient theater twinkle scanner
speed   : 0..255, speed / 64 cycles per second (64 = 1 Hz)
param   : breathe = minimum level, rainbow = hue span (32 = one rainbow), chase / scanner = tail length,
          theater = spacing, twinkle = density (0..255)
segments: up to 4, later ones are drawn over earlier ones, LEDs outside all segments stay dark
"""

from . import protocol as P
from .matrix import parse_color

SEGMENT_DEFAULTS = {"start": 0, "count": 100, "mode": "rainbow", "speed": 24, "param": 32, "brightness": 255,
                    "color": "#ffffff", "color2": "#000000", "reverse": False, "mirror": False}


def _u8(v, name):
    v = int(v)
    if not 0 <= v <= 255:
        raise ValueError(f"{name} must be 0..255, got {v}")
    return v


def _u16(v, name):
    v = int(v)
    if not 0 <= v <= 65535:
        raise ValueError(f"{name} must be 0..65535, got {v}")
    return v


def _hex(c):
    return "#%02x%02x%02x" % c


class StripConfig:
    def __init__(self, data=None, led_count=100):
        self.led_count = led_count
        self.enabled = True
        self.brightness = 48
        self.segments = [self._segment({**SEGMENT_DEFAULTS, "count": led_count})]
        if data:
            self.update(data)

    def _segment(self, s):
        s = {**SEGMENT_DEFAULTS, **s}
        mode = s["mode"]
        if isinstance(mode, int):
            mode = P.STRIP_MODE_NAMES.get(mode, mode)
        if mode not in P.STRIP_MODES:
            raise ValueError(f"unknown strip mode {mode!r}, one of {list(P.STRIP_MODES)}")
        return {"start": _u16(s["start"], "start"), "count": _u16(s["count"], "count"), "mode": mode,
                "speed": _u8(s["speed"], "speed"), "param": _u8(s["param"], "param"),
                "brightness": _u8(s["brightness"], "brightness"),
                "color": _hex(parse_color(s["color"])), "color2": _hex(parse_color(s["color2"], (0, 0, 0))),
                "reverse": bool(s["reverse"]), "mirror": bool(s["mirror"])}

    def update(self, data):
        """Validate + apply a (partial) JSON config. Raises ValueError, leaves self unchanged then."""
        enabled = bool(data.get("enabled", self.enabled))
        brightness = _u8(data.get("brightness", self.brightness), "brightness")
        segments = self.segments
        if "segments" in data:
            segs = data["segments"]
            if not isinstance(segs, list) or len(segs) > P.STRIP_MAX_SEGMENTS:
                raise ValueError(f"segments: a list of at most {P.STRIP_MAX_SEGMENTS}")
            segments = [self._segment(s) for s in segs]
        self.enabled, self.brightness, self.segments = enabled, brightness, segments

    def to_dict(self):
        return {"enabled": self.enabled, "brightness": self.brightness, "led_count": self.led_count,
                "segments": [dict(s) for s in self.segments], "modes": list(P.STRIP_MODES)}

    # ---- wire format ----
    def global_payload(self):
        return P.STRIP_GLOBAL.pack(1 if self.enabled else 0, self.brightness, len(self.segments), 0)

    def segment_payload(self, i):
        s = self.segments[i]
        flags = (P.SEGF_REVERSE if s["reverse"] else 0) | (P.SEGF_MIRROR if s["mirror"] else 0)
        return P.STRIP_SEGMENT.pack(i, P.STRIP_MODES[s["mode"]], s["start"], s["count"], s["speed"], s["param"],
                                    s["brightness"], flags, bytes(parse_color(s["color"])),
                                    bytes(parse_color(s["color2"])))

    def commands(self):
        """Command frames that set the whole configuration (segments first, then global)"""
        frames = [P.command(P.CMD_STRIP_SEGMENT, self.segment_payload(i)) for i in range(len(self.segments))]
        frames.append(P.command(P.CMD_STRIP_GLOBAL, self.global_payload()))
        return frames

    def crc(self):
        """CRC-16/CCITT-FALSE over global + active segments, as reported by the MCU (INFO.strip_crc)"""
        data = self.global_payload() + b"".join(self.segment_payload(i) for i in range(len(self.segments)))
        return P.crc16(data)
