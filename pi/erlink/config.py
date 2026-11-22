"""
Configuration: defaults below, overridden by config.json next to the package (optional, never touched by
deploy.py), plus a state file for settings changed through the API (strip, scene, brightness, volume,
camera, clamp indicator, the match score).
Relative paths are relative to the install directory (the folder that contains the erlink package).
"""

import copy
import json
import logging
import os
import tempfile
import threading

log = logging.getLogger("erlink.config")

BASE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

DEFAULTS = {
    "serial": {
        # stable name of the CH340 (does not change when other USB serial devices appear)
        "port": "/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0",
        "fallback_ports": ["/dev/ttyUSB0"],
        "baud": 2000000,
    },
    "stream": {
        "enabled": True,      # keep a stream running whenever the MCU is there (display + audio + commands)
        "fps": 30,            # packets / matrix frames per second (>= 28.6 with video, 2816 B MCU buffers)
        "side_max": 26,       # command bytes per packet (one strip segment frame)
        "frame_refresh_s": 1.0,  # re-send an unchanged matrix frame this often (glitch recovery)
    },
    "matrix": {
        # 2 tiles of 32 x 8, columns, serpentine (as in led_test_er/Tools/media_stream)
        "tile": "32x8", "tiles": "1x2", "wiring": "columns", "lines": "serpentine",
        "tile_order": "row", "chain": "progressive", "rotate": 0, "flip_x": False, "flip_y": False,
        "color_order": "grb",
        "gamma": 2.2,
        "brightness": 0.04,      # 512 LEDs at full white draw ~30 A: keep it low
        "max_brightness": 0.3,   # API requests above this are clamped
        "current_limit_a": 4.0,  # frames are dimmed when their estimated current is above this (0 = off)
        "font": None,            # TTF / TTC for text scenes, None = first available CJK / DejaVu font
        # clamp state as a size x size square in the top-left corner, over everything except playing media.
        # Colors per state (None = not shown); enabled can be switched in the dashboard (kept in the state file)
        "clamp_indicator": {"enabled": True, "size": 3, "open": "#00ff00", "moving": "#ffc000",
                            "closed": "#ff0000", "offline": None},
    },
    "scene": {"type": "off"},    # idle content of the matrix: off / solid / text / image / score
    "audio": {"volume": 1.0, "duty_center": 0.5, "ramp_ms": 15},
    "media": {
        "dir": "data/media",     # files the API can list / play by name
        "ffmpeg": "ffmpeg", "hwaccel": "none", "fit": "crop", "saturation": 1.3, "normalize": False,
        "visualizer": True, "live_buffer": 0.3, "ffmpeg_log": "error",
    },
    "startup": {
        "on_boot": True,         # play when the MCU (re)boots = relay closed
        "on_power": True,        # play when the MCU input power comes back while the MCU stayed up (USB powered)
        "sound": "sounds/startup.wav",  # any ffmpeg readable file; missing -> built-in chime
        "volume": 1.0,
        "max_mcu_uptime_s": 10,  # first contact after the daemon started: only play for a fresh MCU boot
    },
    "strip": None,               # initial strip config (see strip.py), None = MCU default (dim rainbow)
    "camera": {                  # USB camera for the operator page (camera.py); settings also in the dashboard
        "enabled": True,
        "device": "auto",        # auto = first USB camera (/dev/v4l/by-id/...), a /dev/video* path, or "test"
        "width": 640, "height": 480, "fps": 30,
        "format": "auto",        # auto = the camera's MJPEG if it has one (no CPU), else raw encoded here
        "quality": 0,            # 0 = pass the camera's MJPEG through, 2..31 = re-encode (lower = better, CPU)
        "rotate": 0, "flip": False,  # how the picture is turned / mirrored in the browser (camera mounting)
        "idle_stop_s": 10,       # the camera stops this long after the last viewer left
        "max_clients": 4,
    },
    "mic": {                     # microphone sound for the pages (mic.py), e.g. the camera's own
        "enabled": True,
        "device": "auto",        # auto = the camera's microphone, else the first USB one; plughw:CARD=...,DEV=0; "test"
        "rate": 16000,           # Hz, mono 16 bit (32 KB/s per listener at 16 kHz)
        "idle_stop_s": 10,
        "max_clients": 4,
    },
    "debug": {"period_ms": 100, "log_lines": 500},
    "api": {"host": "0.0.0.0", "port": 8765, "cors": True},
    "state_file": "data/state.json",
}


def deep_merge(base, over):
    out = copy.deepcopy(base)
    for k, v in (over or {}).items():
        if isinstance(v, dict) and isinstance(out.get(k), dict):
            out[k] = deep_merge(out[k], v)
        else:
            out[k] = v
    return out


def resolve(path):
    if not path:
        return path
    path = os.path.expanduser(path)
    return path if os.path.isabs(path) or "://" in path else os.path.join(BASE_DIR, path)


def load(path=None):
    path = path or os.path.join(BASE_DIR, "config.json")
    user = {}
    if os.path.isfile(path):
        with open(path, encoding="utf-8") as f:
            text = f.read()
        if text.strip():
            try:
                user = json.loads(text)
            except ValueError as e:
                raise SystemExit(f"config file {path}: invalid JSON: {e}") from e
            if not isinstance(user, dict):
                raise SystemExit(f"config file {path}: expected a JSON object")
        log.info("config: %s", path)
    return deep_merge(DEFAULTS, user)


class State:
    """Settings changed at run time (API), written atomically to the state file"""

    def __init__(self, path):
        self.path = resolve(path)
        self.lock = threading.Lock()
        self.data = {}
        try:
            with open(self.path, encoding="utf-8") as f:
                self.data = json.load(f)
        except FileNotFoundError:
            pass
        except (OSError, ValueError) as e:
            log.warning("state file %s unreadable (%s), starting fresh", self.path, e)

    def get(self, key, default=None):
        with self.lock:
            return copy.deepcopy(self.data.get(key, default))

    def set(self, key, value):
        with self.lock:
            self.data[key] = copy.deepcopy(value)
            snapshot = json.dumps(self.data, indent=2, ensure_ascii=False)
        try:
            os.makedirs(os.path.dirname(self.path), exist_ok=True)
            fd, tmp = tempfile.mkstemp(dir=os.path.dirname(self.path), prefix=".state-")
            with os.fdopen(fd, "w", encoding="utf-8") as f:
                f.write(snapshot)
            os.replace(tmp, self.path)
        except OSError as e:
            log.warning("cannot save state: %s", e)
