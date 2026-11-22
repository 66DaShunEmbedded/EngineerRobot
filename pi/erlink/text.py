"""
Text on the WS2812 display, rendered here and streamed to the MCU as normal frames (the MCU has no fonts).

POST /api/text with:
  text        "工程 ENGINEER"   lines separated by "\n"
  mode        auto    static when it fits, else scroll (default)
              static  aligned, clipped when too wide
              scroll  marquee, enters at one edge and leaves at the other, repeats after `gap` px
              blink   static, on / off at `blink_hz`
              lines   one line at a time: static for `hold_s` when it fits, else scrolled across once
  direction   left | right                scroll direction
  speed       px per second (24)          scroll speed
  color       "#rrggbb" | [r, g, b] | "rainbow"
  background  "#rrggbb" | [r, g, b]       ("#000000")
  size        font size in px, or "auto": the largest size whose lines fit the display height
  font        font name (GET /api/text/fonts) or path, tried first. Every character is drawn with the first
              font that has it: this one, then fonts in pi/fonts/, a Latin font, the CJK fonts
  bold        thicker strokes (better from a distance)
  smooth      anti-aliased glyphs (default: crisp 1 bit, best on LEDs at full size)
  align       left | center | right      static placement
  gap         px between scroll repeats (default: the display width, one copy at a time)
  blink_hz    2        hold_s   2.0
  duration_s  temporary message: shown this long, then the previous content returns
  loops       temporary message: scroll passes / blinks / line cycles, then the previous content returns
"""

import colorsys
import functools
import logging
import os
import time

import numpy as np

from .config import BASE_DIR
from .matrix import Scene, parse_color

log = logging.getLogger("erlink.text")

MODES = ("auto", "static", "scroll", "blink", "lines")

FONT_DIRS = (os.path.join(BASE_DIR, "fonts"), "/usr/share/fonts", "/usr/local/share/fonts",
             os.path.expanduser("~/.local/share/fonts"), os.path.expanduser("~/.fonts"), "C:/Windows/Fonts")
FONT_EXT = (".ttf", ".ttc", ".otf")
# Default font chain (file names, lower case). Each character is drawn with the first font that has it:
# a crisp Latin font first (digits, letters, punctuation), then CJK fonts. Some CJK fonts have no Latin at
# all (Droid Sans Fallback: every digit / letter is the missing-glyph box), so they must not come first.
LATIN = ("dejavusans-bold.ttf", "notosans-bold.ttf", "liberationsans-bold.ttf", "freesansbold.ttf",
         "arialbd.ttf", "dejavusans.ttf", "notosans-regular.ttf", "liberationsans-regular.ttf", "arial.ttf")
CJK = ("notosanscjk-regular.ttc", "notosanscjksc-regular.otf", "notosanssc-regular.otf", "wqy-zenhei.ttc",
       "wqy-microhei.ttc", "droidsansfallbackfull.ttf", "droidsansfallback.ttf", "msyh.ttc", "simhei.ttf",
       "simsun.ttc")
MISSING = "\U0010FFFD"  # in no font: renders the font's missing-glyph box (what a font draws for a char it lacks)

_fonts = None
_glyphs = {}  # (path, char) -> the font has a real glyph


def _pil():
    try:
        from PIL import Image, ImageDraw, ImageFont
        return Image, ImageDraw, ImageFont
    except ImportError as e:
        raise RuntimeError("Pillow is needed for text (sudo apt install python3-pil)") from e


def fonts():
    """{name: path} of the font files (pi/fonts/ first, then the system), cached"""
    global _fonts
    if _fonts is None:
        found = {}
        for d in FONT_DIRS:
            for root, _dirs, names in sorted(os.walk(d)) if os.path.isdir(d) else ():
                for n in sorted(names):
                    if n.lower().endswith(FONT_EXT) and len(found) < 3000:
                        found.setdefault(os.path.splitext(n)[0], os.path.join(root, n))
        _fonts = found
    return _fonts


def resolve_font(name):
    if not name:
        return None
    if os.path.isfile(name):
        return name
    table = fonts()
    if name in table:
        return table[name]
    low = name.lower()
    for k, p in table.items():
        if k.lower() == low:
            return p
    raise ValueError(f"unknown font {name!r} (GET /api/text/fonts)")


def default_chain():
    """Fonts in pi/fonts/, then the first available Latin font, then every available CJK font"""
    table = fonts()
    own = os.path.join(BASE_DIR, "fonts")
    chain = [p for p in table.values() if p.startswith(own)]
    by_file = {os.path.basename(p).lower(): p for p in table.values()}
    latin = [by_file[f] for f in LATIN if f in by_file]
    chain += latin[:1]
    chain += [by_file[f] for f in CJK if f in by_file]
    return chain


def font_chain(name=None, configured=None):
    """Fonts tried in order for every character: the requested font, the configured one, the defaults"""
    chain = []
    for path in [resolve_font(name), resolve_font(configured)] + default_chain():
        if path and path not in chain:
            chain.append(path)
    return chain or [None]  # None: Pillow's built-in bitmap font


@functools.lru_cache(maxsize=256)
def load_font(path, size):
    _, _, ImageFont = _pil()
    if path:
        try:
            return ImageFont.truetype(path, size)
        except OSError as e:
            raise ValueError(f"cannot load font {path}: {e}") from e
    return ImageFont.load_default()


def _glyph_signature(font, ch):
    Image, ImageDraw, _ = _pil()
    l, t, r, b = font.getbbox(ch)
    img = Image.new("L", (max(1, r - l), max(1, b - t)), 0)
    ImageDraw.Draw(img).text((-l, -t), ch, font=font, fill=255)
    return (l, t, r, b), img.tobytes()


def has_glyph(path, ch):
    """True if the font draws `ch` itself instead of its missing-glyph box"""
    key = (path, ch)
    if key not in _glyphs:
        if path is None:
            _glyphs[key] = True
        else:
            font = load_font(path, 32)
            _glyphs[key] = _glyph_signature(font, ch) != _glyph_signature(font, MISSING)
    return _glyphs[key]


def split_runs(line, chain):
    """Line -> [(chain index, text)]: every character with the first font of the chain that has it"""
    runs = []
    for ch in line:
        if ch.isspace() and runs:  # spaces stay in the current font
            runs[-1][1] += ch
            continue
        idx = next((i for i, path in enumerate(chain) if has_glyph(path, ch)), 0)
        if runs and runs[-1][0] == idx:
            runs[-1][1] += ch
        else:
            runs.append([idx, ch])
    return runs


def render_lines(lines, chain, size, smooth, bold):
    """Lines -> list of alpha arrays (uint8, same height and baseline, ink tight), fonts mixed per character"""
    Image, ImageDraw, _ = _pil()
    faces = [load_font(path, size) for path in chain]
    ascent = max(f.getmetrics()[0] for f in faces)
    descent = max(f.getmetrics()[1] for f in faces)
    stroke = 1 if bold else 0
    pad = 2 + stroke
    h = ascent + descent + 2 * pad
    imgs, top, bottom, used = [], h, 0, set()
    for line in lines:
        runs = split_runs(line, chain)
        widths = [faces[i].getlength(text) for i, text in runs]
        img = Image.new("L", (int(sum(widths)) + 2 * pad + 4, h), 0)
        d = ImageDraw.Draw(img)
        d.fontmode = "L" if smooth else "1"
        x = float(pad)
        for (i, text), w in zip(runs, widths):  # all runs on one baseline
            d.text((x, pad + ascent), text, font=faces[i], fill=255, anchor="ls", stroke_width=stroke,
                   stroke_fill=255)
            x += w
            used.add(i)
        a = np.asarray(img, dtype=np.uint8)
        rows = np.nonzero(a.max(axis=1))[0]
        if rows.size:
            top, bottom = min(top, int(rows[0])), max(bottom, int(rows[-1]) + 1)
        cols = np.nonzero(a.max(axis=0))[0]
        imgs.append(a[:, int(cols[0]):int(cols[-1]) + 1] if cols.size else a[:, :1] * 0)  # ink tight
    if bottom <= top:
        top, bottom = 0, 1
    render_lines.used = sorted(used)
    return [a[top:bottom] for a in imgs]


def fit_size(lines, chain, height, smooth, bold):
    """Largest font size whose stacked lines fit `height` px"""
    best = 6
    for size in range(6, height * 2 + 1):
        masks = render_lines(lines, chain, size, smooth, bold)
        total = sum(m.shape[0] for m in masks) + (len(masks) - 1)
        if total > height:
            break
        best = size
    return best


def _hsv_columns(width, offset):
    """Rainbow: one RGB per display column (float 0..255)"""
    out = np.empty((width, 3), dtype=np.float32)
    for x in range(width):
        out[x] = colorsys.hsv_to_rgb(((x / max(1, width)) + offset) % 1.0, 1.0, 1.0)
    return out * 255.0


class TextScene(Scene):
    kind = "text"

    def __init__(self, layout, params, font_path=None):
        super().__init__(layout, params)
        p = dict(params)
        self.text = str(p.get("text", ""))
        self.mode = p.get("mode", "auto")
        if self.mode not in MODES:
            raise ValueError(f"mode must be one of {MODES}")
        self.direction = p.get("direction", "left")
        if self.direction not in ("left", "right"):
            raise ValueError("direction must be left or right")
        self.speed = max(1.0, float(p.get("speed", 24.0)))
        self.rainbow = str(p.get("color", "")).lower() == "rainbow"
        self.fg = np.array(parse_color(None if self.rainbow else p.get("color"), (255, 255, 255)), dtype=np.float32)
        self.bg = np.array(parse_color(p.get("background"), (0, 0, 0)), dtype=np.float32)
        self.align = p.get("align", "center")
        if self.align not in ("left", "center", "right"):
            raise ValueError("align must be left, center or right")
        self.blink_hz = max(0.1, float(p.get("blink_hz", 2.0)))
        self.hold_s = max(0.2, float(p.get("hold_s", 2.0)))
        self.duration_s = float(p["duration_s"]) if p.get("duration_s") not in (None, "", 0) else None
        self.loops = int(p["loops"]) if p.get("loops") not in (None, "", 0) else None
        smooth, bold = bool(p.get("smooth", False)), bool(p.get("bold", False))
        fw, fh = layout.frame_w, layout.frame_h
        self.fw, self.fh = fw, fh
        self.gap = int(p.get("gap", fw))

        # every character is drawn with the first font of the chain that has it (Latin font, then CJK fonts)
        self.chain = font_chain(p.get("font"), font_path)
        lines = self.text.split("\n") if self.text else [""]
        if str(p.get("size", "auto")) == "auto":
            if self.mode == "lines":  # one line at a time: every line on its own must fit the height
                self.size = min(fit_size([ln], self.chain, fh, smooth, bold) for ln in lines)
            else:  # all lines stacked
                self.size = fit_size(lines, self.chain, fh, smooth, bold)
                if self.mode != "scroll":
                    # shrink to fit the width before scrolling / clipping: down to 3/4 in auto mode (a bit
                    # smaller and still is easier to read than a short scroll), as far as needed when static
                    floor = max(6, (self.size * 3) // 4) if self.mode == "auto" else 6
                    for s in range(self.size, floor - 1, -1):
                        if self._block(lines, s, smooth, bold).shape[1] <= fw:
                            self.size = s
                            break
        else:
            self.size = max(4, int(p["size"]))
        size = self.size

        if self.mode == "lines":
            self.items = [self._block([ln], size, smooth, bold) for ln in lines]
            self.schedule = []
            t = 0.0
            for m in self.items:
                dur = self.hold_s if m.shape[1] <= fw else (fw + m.shape[1]) / self.speed
                self.schedule.append((t, dur))
                t += dur
            self.cycle_s = max(t, 0.1)
            self.block = self.items[0]
        else:
            self.block = self._block(lines, size, smooth, bold)
            if self.mode == "auto":
                self.mode_resolved = "static" if self.block.shape[1] <= fw else "scroll"
        self.mode_resolved = getattr(self, "mode_resolved", self.mode)
        self.width_px = int(self.block.shape[1])
        self.period = self.width_px + max(1, self.gap)
        used = sorted({i for ln in lines for i, _ in split_runs(ln, self.chain)})
        self.fonts_used = [os.path.splitext(os.path.basename(self.chain[i]))[0] if self.chain[i] else "default"
                           for i in used]
        self.t0 = time.monotonic()

    def _block(self, lines, size, smooth, bold):
        """Stacked lines (centered on each other) as one alpha block"""
        masks = render_lines(lines, self.chain, size, smooth, bold)
        w = max(m.shape[1] for m in masks)
        h = sum(m.shape[0] for m in masks) + len(masks) - 1
        block = np.zeros((h, w), dtype=np.uint8)
        y = 0
        for m in masks:
            x = (w - m.shape[1]) // 2
            block[y:y + m.shape[0], x:x + m.shape[1]] = m
            y += m.shape[0] + 1
        return block

    # ---- composition ----
    def _paste(self, alpha, block, x):
        """Paste block into alpha at column x (vertically centered), clipped to the display"""
        bh, bw = block.shape
        y = (self.fh - bh) // 2
        sy0, dy0 = max(0, -y), max(0, y)
        hh = min(bh - sy0, self.fh - dy0)
        sx0, dx0 = max(0, -x), max(0, x)
        ww = min(bw - sx0, self.fw - dx0)
        if hh > 0 and ww > 0:
            np.maximum(alpha[dy0:dy0 + hh, dx0:dx0 + ww], block[sy0:sy0 + hh, sx0:sx0 + ww],
                       out=alpha[dy0:dy0 + hh, dx0:dx0 + ww])

    def _static_x(self, bw):
        if bw > self.fw or self.align == "center":
            return (self.fw - bw) // 2
        return 0 if self.align == "left" else self.fw - bw

    def _scroll(self, alpha, block, travel):
        """Copies of block, one every `period` px, moving by `travel` px; copy 0 enters at the edge"""
        bw, fw, period = block.shape[1], self.fw, self.period
        # first copy that is still (partly) on the display: copies before it have left already
        k = max(0, int((travel - fw - bw) // period) + 1)
        for _ in range(fw // max(1, period) + 2):
            if self.direction == "left":
                x = int(round(fw - travel + k * period))
                if x >= fw:
                    break
            else:
                x = int(round(-bw + travel - k * period))
                if x + bw <= 0:
                    break
            self._paste(alpha, block, x)
            k += 1

    def frame(self, now):
        t = now - self.t0
        alpha = np.zeros((self.fh, self.fw), dtype=np.uint8)
        mode = self.mode_resolved
        if mode == "static":
            self._paste(alpha, self.block, self._static_x(self.block.shape[1]))
        elif mode == "blink":
            if (t * self.blink_hz) % 1.0 < 0.5:
                self._paste(alpha, self.block, self._static_x(self.block.shape[1]))
        elif mode == "scroll":
            self._scroll(alpha, self.block, t * self.speed)
        elif mode == "lines":
            tc = t % self.cycle_s
            for m, (start, dur) in zip(self.items, self.schedule):
                if start <= tc < start + dur:
                    if m.shape[1] <= self.fw:
                        self._paste(alpha, m, self._static_x(m.shape[1]))
                    else:
                        x = int(self.fw - (tc - start) * self.speed) if self.direction == "left" \
                            else int(-m.shape[1] + (tc - start) * self.speed)
                        self._paste(alpha, m, x)
                    break
        a = alpha.astype(np.float32)[:, :, None] / 255.0
        fg = _hsv_columns(self.fw, t * 0.25)[None, :, :] if self.rainbow else self.fg[None, None, :]
        out = self.bg[None, None, :] * (1.0 - a) + fg * a
        return np.clip(out + 0.5, 0, 255).astype(np.uint8).tobytes()

    # ---- temporary messages ----
    def loops_done(self, now):
        t = now - self.t0
        mode = self.mode_resolved
        if mode == "scroll":
            first = self.fw + self.width_px  # the first copy fully through
            return 0 if t * self.speed < first else 1 + int((t * self.speed - first) // self.period)
        if mode == "blink":
            return int(t * self.blink_hz)
        if mode == "lines":
            return int(t // self.cycle_s)
        return int(t // self.hold_s)  # static: one "loop" = hold_s

    def finished(self, now):
        if self.duration_s is not None and now - self.t0 >= self.duration_s:
            return True
        return self.loops is not None and self.loops_done(now) >= self.loops

    @property
    def temporary(self):
        return self.duration_s is not None or self.loops is not None

    def describe(self):
        return {"type": "text", **{k: v for k, v in self.params.items() if k != "type"}}

    def info(self):
        return {"type": "text", "mode": self.mode_resolved, "fonts": self.fonts_used, "size": self.size,
                "width_px": self.width_px, "temporary": self.temporary, "duration_s": self.duration_s,
                "loops": self.loops}
