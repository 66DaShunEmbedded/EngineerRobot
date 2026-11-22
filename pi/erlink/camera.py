"""
USB camera (UVC) for the operator page, as MJPEG: GET /api/camera/stream.mjpg (multipart, shown by any
browser in an <img>), /api/camera/snapshot.jpg, GET / PUT /api/camera.

One ffmpeg process reads the camera while somebody watches; it stops `idle_stop_s` after the last viewer
left, so an unwatched camera costs nothing. UVC cameras compress to MJPEG themselves: those frames are
passed through untouched (no encoding here), only the standard Huffman tables are added to frames that
leave them out (browsers need them). Cameras without MJPEG are encoded by ffmpeg.

Low latency: every viewer always gets the newest frame (a slow Wi-Fi client skips frames instead of
falling behind), and the API keeps the socket send buffer small for the same reason.

device "test" draws a test pattern (no camera, no ffmpeg needed): for the simulator / the dashboard on a PC.
"""

import collections
import glob
import io
import logging
import os
import re
import subprocess
import threading
import time

log = logging.getLogger("erlink.camera")

# Standard Huffman tables (ITU T.81 annex K.3) as one DHT segment: UVC MJPEG frames usually omit them
_DC_BITS_Y = bytes([0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0])
_DC_BITS_C = bytes([0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0])
_DC_VALS = bytes(range(12))
_AC_BITS_Y = bytes([0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7D])
_AC_VALS_Y = bytes.fromhex(
    "01020300041105122131410613516107227114328191a1082342b1c11552d1f0"
    "2433627282090a161718191a25262728292a3435363738393a43444546474849"
    "4a535455565758595a636465666768696a737475767778797a83848586878889"
    "8a92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5"
    "c6c7c8c9cad2d3d4d5d6d7d8d9dae1e2e3e4e5e6e7e8e9eaf1f2f3f4f5f6f7f8"
    "f9fa")
_AC_BITS_C = bytes([0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77])
_AC_VALS_C = bytes.fromhex(
    "000102031104052131061241510761711322328108144291a1b1c109233352f0"
    "156272d10a162434e125f11718191a262728292a35363738393a434445464748"
    "494a535455565758595a636465666768696a737475767778797a828384858687"
    "88898a92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3"
    "c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae2e3e4e5e6e7e8e9eaf2f3f4f5f6f7f8"
    "f9fa")
_DHT_BODY = (b"\x00" + _DC_BITS_Y + _DC_VALS + b"\x10" + _AC_BITS_Y + _AC_VALS_Y
             + b"\x01" + _DC_BITS_C + _DC_VALS + b"\x11" + _AC_BITS_C + _AC_VALS_C)
DHT_SEGMENT = b"\xff\xc4" + (len(_DHT_BODY) + 2).to_bytes(2, "big") + _DHT_BODY

# devices of the Pi itself (ISP, codecs, CSI receiver), never a USB camera
_NOT_CAMERAS = ("pispbe", "rpi-hevc", "rp1-cfe", "bcm2835", "rpivid", "unicam")

# V4L2 ioctls (linux/videodev2.h): cameras, formats, sizes and frame rates straight from the driver
_VIDIOC_QUERYCAP = 0x80685600             # _IOR('V', 0, struct v4l2_capability), 104 B
_VIDIOC_ENUM_FMT = 0xC0405602             # _IOWR('V', 2, struct v4l2_fmtdesc), 64 B
_VIDIOC_ENUM_FRAMESIZES = 0xC02C564A      # _IOWR('V', 74, struct v4l2_frmsizeenum), 44 B
_VIDIOC_ENUM_FRAMEINTERVALS = 0xC034564B  # _IOWR('V', 75, struct v4l2_frmivalenum), 52 B
_CAP_VIDEO_CAPTURE, _CAP_DEVICE_CAPS = 0x00000001, 0x80000000
_FOURCC_FFMPEG = {"MJPG": "mjpeg", "JPEG": "mjpeg", "YUYV": "yuyv422", "UYVY": "uyvy422", "NV12": "nv12",
                  "YU12": "yuv420p", "H264": "h264", "GREY": "gray", "RGB3": "rgb24", "BGR3": "bgr24"}


def _cstr(b):
    return bytes(b).split(b"\0", 1)[0].decode("utf-8", "replace").strip()


def _frame_rates(fd, pix, w, h):
    import fcntl
    import struct
    out = []
    for k in range(32):
        fi = bytearray(52)
        struct.pack_into("<IIII", fi, 0, k, pix, w, h)
        try:
            fcntl.ioctl(fd, _VIDIOC_ENUM_FRAMEINTERVALS, fi, True)
        except OSError:
            break
        if struct.unpack_from("<I", fi, 16)[0] == 1:  # discrete interval num / den seconds
            num, den = struct.unpack_from("<II", fi, 20)
            out.append(den / num if num else 0)
        else:  # stepwise / continuous: the fastest and the slowest
            n0, d0, n1, d1 = struct.unpack_from("<4I", fi, 20)
            out += [d0 / n0 if n0 else 0, d1 / n1 if n1 else 0]
            break
    return sorted({round(f, 2) for f in out if f > 0}, reverse=True)


def v4l2_probe(dev, buf_type=1):
    """{'name', 'bus', 'driver', 'capture', 'formats': [{'format' (ffmpeg name), 'fourcc', 'label',
    'sizes': [{'width', 'height', 'fps': [...]}]}]} from the driver. Raises OSError (gone, no permission)."""
    import fcntl
    import struct
    fd = os.open(dev, os.O_RDWR | os.O_NONBLOCK)
    try:
        cap = bytearray(104)
        fcntl.ioctl(fd, _VIDIOC_QUERYCAP, cap, True)
        caps, dev_caps = struct.unpack_from("<II", cap, 84)
        if caps & _CAP_DEVICE_CAPS:
            caps = dev_caps
        info = {"name": _cstr(cap[16:48]), "bus": _cstr(cap[48:80]), "driver": _cstr(cap[0:16]),
                "capture": bool(caps & _CAP_VIDEO_CAPTURE), "formats": []}
        if buf_type == 1 and not info["capture"]:
            return info  # e.g. the metadata node every UVC camera also has
        for i in range(64):
            fmt = bytearray(64)
            struct.pack_into("<II", fmt, 0, i, buf_type)
            try:
                fcntl.ioctl(fd, _VIDIOC_ENUM_FMT, fmt, True)
            except OSError:
                break
            pix = struct.unpack_from("<I", fmt, 44)[0]
            fourcc = pix.to_bytes(4, "little").decode("ascii", "replace")
            sizes = []
            for j in range(128):
                fs = bytearray(44)
                struct.pack_into("<II", fs, 0, j, pix)
                try:
                    fcntl.ioctl(fd, _VIDIOC_ENUM_FRAMESIZES, fs, True)
                except OSError:
                    break
                discrete = struct.unpack_from("<I", fs, 8)[0] == 1
                if discrete:
                    w, h = struct.unpack_from("<II", fs, 12)
                else:  # stepwise / continuous: the largest
                    _, w, _, _, h, _ = struct.unpack_from("<6I", fs, 12)
                sizes.append({"width": w, "height": h, "fps": _frame_rates(fd, pix, w, h)})
                if not discrete:
                    break
            sizes.sort(key=lambda s: (s["width"] * s["height"], s["width"]), reverse=True)
            info["formats"].append({"format": _FOURCC_FFMPEG.get(fourcc, fourcc.strip().lower()), "fourcc": fourcc,
                                    "label": _cstr(fmt[12:44]), "sizes": sizes})
        return info
    finally:
        os.close(fd)


def _read(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read().strip()
    except OSError:
        return ""


def list_devices():
    """USB cameras (V4L2 capture nodes, in device order): [{'path' (stable /dev/v4l/by-id name), 'dev', 'name',
    'bus', 'formats', 'error'}]. The Pi's own ISP / codec nodes and the cameras' metadata nodes are left out."""
    if not os.path.isdir("/sys/class/video4linux"):
        return []
    links = {}
    for pattern in ("/dev/v4l/by-id/*", "/dev/v4l/by-path/*"):
        for p in sorted(glob.glob(pattern)):
            links.setdefault(os.path.realpath(p), p)
    out = []
    for d in sorted(glob.glob("/sys/class/video4linux/video*"), key=lambda p: int(re.sub(r"\D", "", p) or 0)):
        if "/usb" not in os.path.realpath(os.path.join(d, "device")):
            continue
        dev = "/dev/" + os.path.basename(d)
        try:
            info = v4l2_probe(dev)
            info["error"] = None
        except OSError as e:
            info = {"name": _read(os.path.join(d, "name")), "bus": "", "driver": "", "capture": True, "formats": [],
                    "error": e.strerror or str(e)}
        if info["capture"]:
            out.append({**info, "path": links.get(dev, dev), "dev": dev})
    return out


def _rank(dev):
    """Best camera for 'auto': has MJPEG (no CPU here), has color (an infrared node is gray only), biggest picture"""
    fmts = dev.get("formats") or []
    area = max((s["width"] * s["height"] for f in fmts for s in f["sizes"]), default=0)
    return (any(f["format"] == "mjpeg" for f in fmts), any(f["format"] != "gray" for f in fmts), area)


def pick_auto(devices):
    usable = [d for d in devices if not d.get("error")]
    return max(usable, key=_rank) if usable else None  # max() keeps the first of equals: device order


def ensure_dht(jpeg):
    """Adds the standard Huffman tables when a JPEG has none (MJPEG from UVC cameras)"""
    if jpeg[:2] != b"\xff\xd8":
        return jpeg
    i, n = 2, len(jpeg)
    while i + 4 <= n and jpeg[i] == 0xFF:
        marker = jpeg[i + 1]
        if marker == 0xC4:
            return jpeg
        if marker == 0xDA:  # start of scan without tables
            return jpeg[:2] + DHT_SEGMENT + jpeg[2:]
        if marker == 0xFF:  # fill byte
            i += 1
            continue
        i += 2 + int.from_bytes(jpeg[i + 2:i + 4], "big")
    return jpeg


def find_device():
    """The best USB camera (pick_auto), else /dev/v4l/by-id/*-video-index0, else the first capture device"""
    try:
        best = pick_auto(list_devices())
    except (OSError, ImportError):  # ImportError: no fcntl (not Linux)
        best = None
    if best is not None:
        return best["path"]
    ids = sorted(glob.glob("/dev/v4l/by-id/*-video-index0"))
    if ids:
        return ids[0]
    for d in sorted(glob.glob("/sys/class/video4linux/video*"), key=lambda p: int(re.sub(r"\D", "", p) or 0)):
        try:
            with open(os.path.join(d, "name"), encoding="utf-8") as f:
                name = f.read().strip().lower()
            with open(os.path.join(d, "index"), encoding="utf-8") as f:
                index = f.read().strip()
        except OSError:
            continue
        if index == "0" and not any(x in name for x in _NOT_CAMERAS):
            return "/dev/" + os.path.basename(d)
    return None


def list_formats(ffmpeg, device):
    """{'mjpeg': [(w, h), ...], 'yuyv422': [...]} from ffmpeg -list_formats"""
    try:
        p = subprocess.run([ffmpeg, "-hide_banner", "-f", "v4l2", "-list_formats", "all", "-i", device],
                           capture_output=True, text=True, errors="replace", timeout=8)
    except (OSError, subprocess.TimeoutExpired):
        return {}
    out = {}
    for line in p.stderr.splitlines():
        m = re.search(r"(Compressed|Raw)\s*:\s*(\S+)\s*:\s*(.+?)\s*:\s*((?:\d+x\d+\s*)+)$", line)
        if m:
            out[m.group(2)] = [tuple(int(v) for v in s.split("x")) for s in m.group(4).split()]
    return out


def pick_size(sizes, w, h):
    """The requested size if the camera has it, else the largest one not bigger, else the smallest"""
    if not sizes or (w, h) in sizes:
        return w, h
    smaller = [s for s in sizes if s[0] * s[1] <= w * h]
    return max(smaller, key=lambda s: s[0] * s[1]) if smaller else min(sizes, key=lambda s: s[0] * s[1])


def read_mpjpeg(stream):
    """JPEG frames from ffmpeg's mpjpeg output (boundary + headers + Content-length bytes)"""
    length = None
    while True:
        line = stream.readline()
        if not line:
            return
        line = line.strip()
        if not line:
            if length is not None:
                data = stream.read(length)
                if len(data) < length:
                    return
                yield data
                length = None
            continue
        if line[:15].lower() == b"content-length:":
            try:
                length = int(line[15:])
            except ValueError:
                length = None


class Camera:
    DEFAULTS = {"enabled": True, "device": "auto", "width": 640, "height": 480, "fps": 30, "format": "auto",
                "quality": 0, "rotate": 0, "flip": False, "idle_stop_s": 10, "max_clients": 4}
    EDITABLE = ("enabled", "device", "width", "height", "fps", "format", "quality", "rotate", "flip")

    def __init__(self, cfg, ffmpeg=None, state=None):
        self.cfg = {**self.DEFAULTS, **(cfg or {})}
        self.state = state
        if state is not None:
            self.cfg.update({k: v for k, v in (state.get("camera") or {}).items() if k in self.EDITABLE})
        self.ffmpeg = ffmpeg
        self.cond = threading.Condition()
        self.frame = None
        self.seq = 0
        self.frame_time = 0.0
        self.clients = 0
        self.idle_since = time.monotonic()
        self.generation = 0  # +1 on every configuration change: the running capture restarts
        self.proc = None
        self._reader = None
        self.closed = False
        self.error = None
        self.active = None  # what runs: device, format, size, mode
        self.stderr = collections.deque(maxlen=12)
        self.fps = 0.0
        self.frame_bytes = 0
        self._formats = {}
        self._placeholder = (None, None)
        self.thread = threading.Thread(target=self._manage, name="camera", daemon=True)

    # ---- lifecycle ----
    def start(self):
        self.thread.start()

    def close(self):
        with self.cond:
            self.closed = True
            self.cond.notify_all()
        self._kill()

    def acquire(self):
        """A viewer arrives (False: too many). Starts the camera."""
        with self.cond:
            if self.clients >= int(self.cfg["max_clients"]):
                return False
            self.clients += 1
            self.cond.notify_all()
            return True

    def release(self):
        with self.cond:
            self.clients = max(0, self.clients - 1)
            if self.clients == 0:
                self.idle_since = time.monotonic()
            self.cond.notify_all()

    def wait_frame(self, after_seq, timeout):
        """-> (seq, jpeg) newer than after_seq, or None after timeout"""
        with self.cond:
            self.cond.wait_for(lambda: self.seq != after_seq and self.frame is not None or self.closed, timeout)
            if self.closed or self.frame is None or self.seq == after_seq:
                return None
            return self.seq, self.frame

    def snapshot(self, timeout=4.0):
        if not self.acquire():
            raise RuntimeError("too many camera viewers")
        try:
            with self.cond:  # a frame from the last second is fine
                if self.frame is not None and time.monotonic() - self.frame_time < 1.0:
                    return self.frame
                seq = self.seq
            got = self.wait_frame(seq, timeout)
            if got is None:
                raise RuntimeError(f"no picture from the camera: {self.error or 'starting'}")
            return got[1]
        finally:
            self.release()

    # ---- configuration ----
    def configure(self, params):
        new = dict(self.cfg)
        for k, v in params.items():
            if k not in self.EDITABLE:
                raise ValueError(f"unknown camera setting {k!r} ({', '.join(self.EDITABLE)})")
            new[k] = v
        try:
            new["width"], new["height"], fps = int(new["width"]), int(new["height"]), float(new["fps"])
            new["fps"] = int(fps) if fps.is_integer() else round(fps, 2)  # cameras also have 7.5 fps and such
            new["quality"], new["rotate"] = int(new["quality"]), int(new["rotate"])
        except (TypeError, ValueError) as e:
            raise ValueError(f"camera: {e}") from e
        if not (16 <= new["width"] <= 3840 and 16 <= new["height"] <= 2160 and 1 <= new["fps"] <= 120):
            raise ValueError("camera: width 16..3840, height 16..2160, fps 1..120")
        if new["quality"] and not 2 <= new["quality"] <= 31:
            raise ValueError("camera quality: 0 (camera's own MJPEG) or 2..31 (re-encoded, lower = better)")
        if new["rotate"] not in (0, 90, 180, 270):
            raise ValueError("camera rotate: 0, 90, 180 or 270")
        new["flip"], new["enabled"] = bool(new["flip"]), bool(new["enabled"])
        new["device"] = str(new["device"] or "auto")
        new["format"] = str(new["format"] or "auto")
        capture_keys = ("enabled", "device", "width", "height", "fps", "format", "quality")
        restart = any(new[k] != self.cfg[k] for k in capture_keys)
        with self.cond:
            self.cfg = new
            if restart:
                self.generation += 1
                self.error = None
            self.cond.notify_all()
        if self.state is not None:
            self.state.set("camera", {k: new[k] for k in self.EDITABLE})
        return self.status()

    def devices(self):
        """Cameras to choose from (GET /api/camera/devices): USB cameras with their formats, sizes and frame
        rates, which one 'auto' takes, what is selected and what runs"""
        devs = list_devices()
        best = pick_auto(devs)
        for d in devs:
            d["auto"] = d is best
        with self.cond:
            active = (self.active or {}).get("device")
            selected = self.cfg["device"]
        return {"devices": devs, "auto": best["path"] if best else None, "selected": selected, "active": active}

    # ---- status ----
    def status(self):
        with self.cond:
            age = time.monotonic() - self.frame_time if self.frame is not None else None
            running = self.proc is not None or (self.active or {}).get("mode") == "test pattern"
            if not self.cfg["enabled"]:
                st = "off"
            elif self.error and not (age is not None and age < 2.0):
                st = "error"
            elif self.clients == 0 and not running:
                st = "idle"
            elif age is not None and age < 2.0:
                st = "live"
            else:
                st = "starting"
            return {"state": st, "error": self.error, "clients": self.clients,
                    "fps": round(self.fps, 1) if st == "live" else 0.0,
                    "frame_kb": round(self.frame_bytes / 1024, 1), "last_frame_age_s": None if age is None else round(age, 2),
                    "active": self.active, "rotate": self.cfg["rotate"], "flip": self.cfg["flip"],
                    "config": {k: self.cfg[k] for k in self.EDITABLE}}

    def placeholder(self):
        """JPEG shown while there is no picture (also keeps idle viewer connections checked)"""
        msg = "No camera" if not self.cfg["enabled"] else (self.error or "Camera starting")
        key = (msg, self.cfg["width"], self.cfg["height"])
        if self._placeholder[0] == key:
            return self._placeholder[1]
        try:
            from PIL import Image, ImageDraw
        except ImportError:
            return None
        w, h = self.cfg["width"], self.cfg["height"]
        img = Image.new("RGB", (w, h), (34, 35, 38))
        d = ImageDraw.Draw(img)
        for x in range(-h, w, 24):  # hatching: clearly not a live picture
            d.line([(x, h), (x + h, 0)], fill=(44, 45, 48), width=6)
        y = h // 2 - 10
        for i, line in enumerate((msg[:60], msg[60:120])):
            if line:
                tw = d.textlength(line)
                d.text(((w - tw) / 2, y + i * 14), line, fill=(200, 200, 196))
        buf = io.BytesIO()
        img.save(buf, "JPEG", quality=70)
        self._placeholder = (key, buf.getvalue())
        return self._placeholder[1]

    # ---- capture ----
    def _publish(self, jpeg):
        now = time.monotonic()
        with self.cond:
            dt = now - self.frame_time if self.frame is not None else 0.0
            if 0 < dt < 2.0:
                self.fps += (1.0 / dt - self.fps) * 0.1
            self.frame, self.frame_time, self.frame_bytes = jpeg, now, len(jpeg)
            self.seq += 1
            self.error = None
            self.cond.notify_all()

    def _manage(self):
        while True:
            with self.cond:
                self.cond.wait_for(lambda: self.closed or (self.clients > 0 and self.cfg["enabled"]))
                if self.closed:
                    return
                cfg, gen = dict(self.cfg), self.generation
            failed = False
            try:
                if cfg["device"] == "test":
                    self._run_test(cfg, gen)
                else:
                    failed = not self._run_ffmpeg(cfg, gen)
            except Exception as e:  # noqa: BLE001 - keep the manager alive, report the problem
                log.exception("camera")
                self.error, failed = f"camera: {e}", True
            finally:
                self._kill()
                reader, self._reader = self._reader, None
                if reader is not None:  # ffmpeg is gone: its last frames are read (or dropped) now
                    reader.join(timeout=2.0)
                with self.cond:  # no stale picture for the next viewer
                    self.active, self.frame, self.fps = None, None, 0.0
            if failed:  # retry later (unplugged, busy ...), sooner when the configuration changes
                with self.cond:
                    self.cond.wait_for(lambda: self.closed or self.generation != gen, timeout=3.0)

    def _keep_running(self, gen, started):
        """Under self.cond"""
        if self.closed or self.generation != gen or not self.cfg["enabled"]:
            return False
        if self.clients == 0 and time.monotonic() - max(self.idle_since, started) > float(self.cfg["idle_stop_s"]):
            return False
        return True

    def _device(self, cfg):
        dev = cfg["device"]
        if dev == "auto":
            dev = find_device()
            if dev is None:
                raise FileNotFoundError("no USB camera found (plug it into the Pi)")
        elif not os.path.exists(dev):
            raise FileNotFoundError(f"camera {dev} not found")
        return dev

    def _formats_of(self, dev):
        """{ffmpeg format: [(w, h, [fps, ...]), ...]}: from the driver, else from ffmpeg (sizes only)"""
        if not self._formats.get(dev):
            try:
                self._formats[dev] = {f["format"]: [(s["width"], s["height"], s["fps"]) for s in f["sizes"]]
                                      for f in v4l2_probe(dev)["formats"]}
            except (OSError, ImportError):
                self._formats[dev] = {k: [(w, h, []) for w, h in v]
                                      for k, v in list_formats(self.ffmpeg, dev).items()}
        return self._formats[dev]

    def _command(self, cfg, dev):
        formats = self._formats_of(dev)
        fmt = cfg["format"]
        if fmt == "auto":  # the camera's MJPEG: no encoding here; else a color format (not an infrared one)
            colors = [f for f in formats if f != "gray"]
            fmt = "mjpeg" if "mjpeg" in formats or not formats else (colors or list(formats))[0]
        sizes = formats.get(fmt, [])
        w, h = pick_size([(s[0], s[1]) for s in sizes], cfg["width"], cfg["height"])
        rates = next((s[2] for s in sizes if (s[0], s[1]) == (w, h)), [])
        fps = cfg["fps"]
        if rates and fps not in rates:  # the nearest rate the camera has at this size (higher on a tie)
            fps = min(rates, key=lambda r: (abs(r - fps), -r))
        fps_arg = str(int(fps)) if float(fps).is_integer() else str(fps)
        encode = fmt != "mjpeg" or cfg["quality"] > 0
        cmd = [self.ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin", "-fflags", "nobuffer",
               "-f", "v4l2", "-input_format", fmt, "-framerate", fps_arg, "-video_size", f"{w}x{h}",
               "-i", dev, "-an"]
        cmd += ["-c:v", "mjpeg", "-q:v", str(cfg["quality"] or 5)] if encode else ["-c:v", "copy"]
        cmd += ["-f", "mpjpeg", "-flush_packets", "1", "pipe:1"]
        active = {"device": dev, "format": fmt, "width": w, "height": h, "fps": fps,
                  "mode": "encoded here" if encode else "camera MJPEG (pass-through)",
                  "mode_id": "encoded" if encode else "passthrough"}
        return cmd, active

    def _run_ffmpeg(self, cfg, gen):
        """True: stopped on purpose (no viewers, new configuration), False: failed"""
        if not self.ffmpeg:
            self.error = "ffmpeg is not installed (sudo apt install ffmpeg)"
            return False
        try:
            dev = self._device(cfg)
        except FileNotFoundError as e:
            self.error = str(e)
            return False
        cmd, active = self._command(cfg, dev)
        log.info("camera: %s %s %dx%d @ %d fps (%s)", dev, active["format"], active["width"], active["height"],
                 active["fps"], active["mode"])
        self.stderr.clear()
        proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        with self.cond:
            self.proc, self.active = proc, active
        threading.Thread(target=self._read_stderr, args=(proc,), daemon=True).start()
        reader = threading.Thread(target=self._read_frames, args=(proc,), daemon=True)
        self._reader = reader
        reader.start()
        started = time.monotonic()
        with self.cond:
            while True:
                if not self._keep_running(gen, started):
                    return True
                if proc.poll() is not None or not reader.is_alive():
                    break
                if self.frame_time < started and time.monotonic() - started > 6.0:
                    self.error = "the camera sends no pictures"
                    self._formats.pop(dev, None)
                    return False
                self.cond.wait(0.5)
        reader.join(timeout=1.0)
        detail = " | ".join(self.stderr) or f"ffmpeg exited ({proc.returncode})"
        self.error = f"camera stopped: {detail}"[:300]
        self._formats.pop(dev, None)  # re-read the formats (maybe another camera now)
        log.warning("%s", self.error)
        return False

    def _read_frames(self, proc):
        try:
            for jpeg in read_mpjpeg(proc.stdout):
                self._publish(ensure_dht(jpeg))
        except (OSError, ValueError):
            pass

    def _read_stderr(self, proc):
        try:
            for raw in proc.stderr:
                line = raw.decode("utf-8", "replace").strip()
                if line:
                    self.stderr.append(line)
        except (OSError, ValueError):
            pass

    def _kill(self):
        with self.cond:
            proc, self.proc = self.proc, None
        if proc is None:
            return
        try:
            proc.terminate()
            proc.wait(timeout=2.0)
        except subprocess.TimeoutExpired:
            proc.kill()
        except OSError:
            pass
        for s in (proc.stdout, proc.stderr):
            try:
                s.close()
            except OSError:
                pass

    def _run_test(self, cfg, gen):
        """Moving test pattern with a clock (Pillow): no camera needed"""
        from PIL import Image, ImageDraw
        w, h, fps = cfg["width"], cfg["height"], cfg["fps"]
        with self.cond:
            self.active = {"device": "test", "format": "mjpeg", "width": w, "height": h, "fps": fps,
                           "mode": "test pattern", "mode_id": "test"}
        started = time.monotonic()
        bars = [(192, 192, 192), (192, 192, 0), (0, 192, 192), (0, 192, 0), (192, 0, 192), (192, 0, 0),
                (0, 0, 192)]
        n = 0
        next_t = time.monotonic()
        while True:
            with self.cond:
                if not self._keep_running(gen, started):
                    return
            img = Image.new("RGB", (w, h))
            d = ImageDraw.Draw(img)
            for i, c in enumerate(bars):
                d.rectangle([i * w // len(bars), 0, (i + 1) * w // len(bars), h * 2 // 3], fill=c)
            x = int((n * 4) % (w + 40)) - 40
            d.rectangle([x, h * 2 // 3 + 8, x + 40, h - 8], fill=(255, 255, 255))
            d.text((10, h * 2 // 3 + 12), f"test pattern {time.strftime('%H:%M:%S')}.{int(time.time() * 10) % 10}  "
                                          f"frame {n}", fill=(255, 80, 80))
            buf = io.BytesIO()
            img.save(buf, "JPEG", quality=75)
            self._publish(buf.getvalue())
            n += 1
            next_t += 1.0 / fps
            delay = next_t - time.monotonic()
            if delay > 0:
                time.sleep(delay)
            else:
                next_t = time.monotonic()
