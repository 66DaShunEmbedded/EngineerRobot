"""
WS2812 matrix: layout (LED wiring order), RGB -> wire bytes encoder, and the idle scenes
(text lives in erlink/text.py).

Layout / encoder come from led_test_er/Tools/media_stream/ws2812_stream.py (same mapping as
Modules/ws2812/ws2812_matrix.cpp). The MCU shows the wire bytes as they are (ShowRaw), so gamma,
brightness, color order and wiring order are all applied here.
"""

import logging
import operator
import os
import re
import time

log = logging.getLogger("erlink.matrix")

COLOR_ORDERS = {"grb": (1, 0, 2), "rgb": (0, 1, 2), "brg": (2, 0, 1), "rbg": (0, 2, 1), "gbr": (1, 2, 0),
                "bgr": (2, 1, 0)}


def parse_size(text):
    m = re.fullmatch(r"(\d+)[xX](\d+)", str(text))
    if not m:
        raise ValueError(f"size must be WxH, got {text!r}")
    return int(m.group(1)), int(m.group(2))


def parse_color(value, default=(255, 255, 255)):
    """'#rrggbb', 'rrggbb', [r, g, b] or None -> (r, g, b)"""
    if value is None:
        return tuple(default)
    if isinstance(value, (list, tuple)) and len(value) == 3:
        return tuple(max(0, min(255, int(c))) for c in value)
    s = str(value).strip().lstrip("#")
    if re.fullmatch(r"[0-9a-fA-F]{6}", s):
        return tuple(int(s[i:i + 2], 16) for i in (0, 2, 4))
    raise ValueError(f"bad color {value!r} (use '#rrggbb' or [r, g, b])")


class Layout:
    def __init__(self, cfg):
        self.tw, self.th = parse_size(cfg["tile"])
        self.tx, self.ty = parse_size(cfg["tiles"])
        self.width = self.tw * self.tx
        self.height = self.th * self.ty
        self.wiring = cfg["wiring"]
        self.lines = cfg["lines"]
        self.order = cfg["tile_order"]
        self.chain = cfg["chain"]
        self.rotate = int(cfg["rotate"])
        self.flip_x = bool(cfg["flip_x"])
        self.flip_y = bool(cfg["flip_y"])
        self.color_order = cfg["color_order"]
        if self.rotate not in (0, 90, 180, 270):
            raise ValueError("rotate must be 0, 90, 180 or 270")
        # source image size: rotated by 90 / 270 the image is height x width
        if self.rotate in (90, 270):
            self.frame_w, self.frame_h = self.height, self.width
        else:
            self.frame_w, self.frame_h = self.width, self.height
        self.count = self.width * self.height
        self.frame_size = self.frame_w * self.frame_h * 3
        self.perm = self._build_perm()

    def index(self, x, y):
        tw, th = self.tw, self.th
        tx, ty = x // tw, y // th
        if self.order == "row":
            if self.chain == "serpentine" and ty % 2:
                tx = self.tx - 1 - tx
            tile = ty * self.tx + tx
        else:
            if self.chain == "serpentine" and tx % 2:
                ty = self.ty - 1 - ty
            tile = tx * self.ty + ty
        lx, ly = x % tw, y % th
        serp = self.lines == "serpentine"
        if self.wiring == "rows":
            local = ly * tw + ((tw - 1 - lx) if (serp and ly % 2) else lx)
        else:
            local = lx * th + ((th - 1 - ly) if (serp and lx % 2) else ly)
        return tile * tw * th + local

    def _image_pixel(self, x, y):
        """display (x, y) -> source image pixel (ix, iy)"""
        if self.flip_x:
            x = self.width - 1 - x
        if self.flip_y:
            y = self.height - 1 - y
        fw, fh = self.frame_w, self.frame_h
        if self.rotate == 90:
            return y, fh - 1 - x
        if self.rotate == 180:
            return fw - 1 - x, fh - 1 - y
        if self.rotate == 270:
            return fw - 1 - y, x
        return x, y

    def _build_perm(self):
        chan = COLOR_ORDERS[self.color_order]
        src_of_led = [0] * self.count
        for y in range(self.height):
            for x in range(self.width):
                ix, iy = self._image_pixel(x, y)
                src_of_led[self.index(x, y)] = (iy * self.frame_w + ix) * 3
        perm = []
        for led in range(self.count):
            perm.extend(src_of_led[led] + c for c in chan)
        return perm


class Encoder:
    """RGB24 frame (frame_w x frame_h) -> WS2812 wire bytes, gamma + brightness + current limit"""

    MA_PER_UNIT = 20.0 / 255.0  # ~20 mA per color channel at full on
    MA_IDLE = 0.6               # per LED, all off

    def __init__(self, layout, gamma=2.2, brightness=0.04, max_brightness=0.3, current_limit_a=4.0):
        self.layout = layout
        self.gamma = gamma
        self.max_brightness = max_brightness
        self.current_limit_a = current_limit_a
        self.getter = operator.itemgetter(*layout.perm)
        self.brightness = None
        self.lut = None
        self.set_brightness(brightness)

    def set_brightness(self, b):
        b = max(0.0, min(float(b), self.max_brightness))
        self.brightness = b
        g = self.gamma
        self.lut = bytes(min(255, round(255.0 * ((v / 255.0) ** g) * b)) for v in range(256))

    def encode(self, rgb):
        wire = bytes(self.getter(rgb.translate(self.lut)))
        if self.current_limit_a > 0:
            ma = sum(wire) * self.MA_PER_UNIT + self.layout.count * self.MA_IDLE
            if ma > self.current_limit_a * 1000.0:
                k = self.current_limit_a * 1000.0 / ma
                wire = wire.translate(bytes(int(v * k) for v in range(256)))
        return wire

    def estimate_current_a(self, wire):
        return (sum(wire) * self.MA_PER_UNIT + self.layout.count * self.MA_IDLE) / 1000.0


# =====================================================================================================
# Idle scenes: what the matrix shows when no video is playing. frame(now) -> RGB24 bytes of the source
# image (layout.frame_w x layout.frame_h); the encoder maps it onto the LEDs.
# =====================================================================================================
class Scene:
    """With "duration_s" a scene is temporary: shown over everything, then the previous content returns"""

    kind = "off"

    def __init__(self, layout, params=None):
        self.layout = layout
        self.params = dict(params or {})
        self.black = bytes(layout.frame_size)
        d = self.params.get("duration_s")
        self.duration_s = float(d) if d not in (None, "", 0) else None
        self.t0 = time.monotonic()

    def frame(self, now):
        return self.black

    def describe(self):
        return {"type": self.kind, **self.params}

    @property
    def temporary(self):
        return self.duration_s is not None

    def finished(self, now):
        return self.duration_s is not None and now - self.t0 >= self.duration_s

    def info(self):
        return {"type": self.kind, "temporary": self.temporary, "duration_s": self.duration_s}


class SolidScene(Scene):
    kind = "solid"

    def __init__(self, layout, params):
        super().__init__(layout, params)
        self.data = bytes(parse_color(params.get("color"))) * (layout.frame_w * layout.frame_h)

    def frame(self, now):
        return self.data


def _pil():
    try:
        from PIL import Image, ImageDraw, ImageFont  # noqa: F401
        return Image, ImageDraw, ImageFont
    except ImportError as e:
        raise RuntimeError("Pillow is needed for text / image scenes (apt install python3-pil)") from e


def fit_image(img, w, h, fit):
    Image, _, _ = _pil()
    img = img.convert("RGB")
    box = Image.Resampling.BOX
    if fit == "stretch":
        return img.resize((w, h), box)
    sx, sy = w / img.width, h / img.height
    scale = max(sx, sy) if fit == "crop" else min(sx, sy)
    nw, nh = max(1, round(img.width * scale)), max(1, round(img.height * scale))
    img = img.resize((nw, nh), box)
    out = Image.new("RGB", (w, h))
    out.paste(img, ((w - nw) // 2, (h - nh) // 2))
    return out


class ImageScene(Scene):
    """Still image or animated GIF / WebP / APNG (frame durations are honored)"""

    kind = "image"

    def __init__(self, layout, params):
        super().__init__(layout, params)
        Image, _, _ = _pil()
        path = params.get("path")
        if not path or not os.path.isfile(path):
            raise ValueError(f"image not found: {path!r}")
        fit = params.get("fit", "crop")
        img = Image.open(path)
        self.frames, self.times = [], []
        total = 0.0
        for i in range(getattr(img, "n_frames", 1)):
            img.seek(i)
            self.frames.append(fit_image(img, layout.frame_w, layout.frame_h, fit).tobytes())
            total += max(0.02, img.info.get("duration", 100) / 1000.0)
            self.times.append(total)
        self.period = total
        self.t0 = time.monotonic()

    def frame(self, now):
        if len(self.frames) == 1:
            return self.frames[0]
        t = (now - self.t0) % self.period
        for data, end in zip(self.frames, self.times):
            if t < end:
                return data
        return self.frames[-1]


SCENES = ("off", "solid", "text", "image", "score")


def make_scene(layout, params, font_path=None, score=None):
    """Scene from its JSON description: off / solid / text (erlink/text.py) / image / score (erlink/score.py)"""
    params = dict(params or {"type": "off"})
    kind = params.pop("type", "off")
    if kind == "text":
        from .text import TextScene  # imported here: text.py builds on this module
        return TextScene(layout, params, font_path)
    if kind == "score":
        from .score import ScoreScene
        return ScoreScene(layout, params, score)
    if kind == "solid":
        return SolidScene(layout, params)
    if kind == "image":
        return ImageScene(layout, params)
    if kind == "off":
        return Scene(layout, params)
    raise ValueError(f"unknown scene {kind!r}, one of {list(SCENES)}")
