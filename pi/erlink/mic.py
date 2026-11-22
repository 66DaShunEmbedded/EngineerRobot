"""
Microphone for the dashboard, e.g. the one in the Logitech BRIO: GET /api/mic/stream.pcm streams raw 16-bit
mono PCM (audio/L16) that the pages play with the Web Audio API; GET / PUT /api/mic, GET /api/mic/devices.

One ffmpeg process records (ALSA) while somebody listens and stops `idle_stop_s` after the last listener.
ALSA's plughw converts to the chosen rate and to mono, so any USB microphone works. Each listener has a short
queue (0.5 s): a slow link drops old audio instead of adding delay; the pages keep ~0.1 s of cushion.

"auto" takes the microphone of the camera (same USB device), else the first USB microphone.
device "test" plays a test tone (no microphone, no ffmpeg needed).
"""

import collections
import logging
import math
import os
import re
import subprocess
import threading
import time

import numpy as np

log = logging.getLogger("erlink.mic")


def _usb_of(sys_device_link):
    """sysfs 'device' link of a sound card / video node -> its USB device folder (None: not USB)"""
    p = os.path.realpath(sys_device_link)
    if "/usb" not in p or not os.path.exists(p):
        return None
    # the link points at one interface of the device (".../2-1/2-1:1.2"): the device is its parent
    return os.path.dirname(p) if re.search(r":\d+\.\d+$", p) else p


def camera_usb(path):
    """USB device folder of a camera (/dev/v4l/by-id/... or /dev/videoN), None if unknown"""
    if not path or path in ("auto", "test"):
        return None
    node = os.path.basename(os.path.realpath(path))
    return _usb_of(f"/sys/class/video4linux/{node}/device")


def list_inputs():
    """ALSA capture devices: [{'device': 'plughw:CARD=BRIO,DEV=0', 'card', 'id', 'name', 'pcm', 'usb'}]"""
    try:
        with open("/proc/asound/cards", encoding="utf-8") as f:
            cards_txt = f.read()
        with open("/proc/asound/pcm", encoding="utf-8") as f:
            pcm_lines = f.read().splitlines()
    except OSError:
        return []
    cards = {}
    for m in re.finditer(r"^\s*(\d+)\s+\[([^\]\s]+)\s*\]:\s*(\S+)\s+-\s+(.+)$", cards_txt, re.M):
        cards[int(m.group(1))] = {"id": m.group(2), "name": m.group(4).strip()}
    out = []
    for line in pcm_lines:  # "02-00: USB Audio : USB Audio : capture 1"
        m = re.match(r"(\d+)-(\d+):\s*(.*)$", line)
        if not m:
            continue
        parts = [p.strip() for p in m.group(3).split(" : ")]
        if not any(p.startswith("capture") for p in parts[1:]):
            continue
        card, dev = int(m.group(1)), int(m.group(2))
        c = cards.get(card, {"id": str(card), "name": f"card {card}"})
        out.append({"device": f"plughw:CARD={c['id']},DEV={dev}", "card": card, "id": c["id"], "name": c["name"],
                    "pcm": parts[1] if len(parts) > 2 else parts[0],
                    "usb": _usb_of(f"/sys/class/sound/card{card}/device")})
    return out


def pick_input(inputs, camera_path):
    """The camera's own microphone, else the first USB microphone, else the first one"""
    cam = camera_usb(camera_path)
    if cam:
        for i in inputs:
            if i["usb"] == cam:
                return i
    usb = [i for i in inputs if i["usb"]]
    return (usb or inputs or [None])[0]


class _Listener:
    def __init__(self, rate, gen):
        self.chunks = collections.deque(maxlen=25)  # 0.5 s of 20 ms pieces: older audio is dropped
        self.rate, self.gen, self.ended = rate, gen, False


class Microphone:
    DEFAULTS = {"enabled": True, "device": "auto", "rate": 16000, "idle_stop_s": 10, "max_clients": 4}
    EDITABLE = ("enabled", "device", "rate")
    RATES = (8000, 16000, 24000, 32000, 48000)
    CHUNK_S = 0.02

    def __init__(self, cfg, ffmpeg=None, state=None, camera=None):
        self.cfg = {**self.DEFAULTS, **(cfg or {})}
        self.state = state
        if state is not None:
            self.cfg.update({k: v for k, v in (state.get("mic") or {}).items() if k in self.EDITABLE})
        self.ffmpeg = ffmpeg
        self.camera = camera  # "auto" follows the camera's USB device
        self.cond = threading.Condition()
        self.listeners = []
        self.generation = 0  # +1 on every configuration change: recording restarts, streams end (new rate)
        self.proc = None
        self._reader = None
        self.closed = False
        self.error = None
        self.active = None
        self.stderr = collections.deque(maxlen=12)
        self.idle_since = time.monotonic()
        self.peak = 0.0
        self.last_chunk = 0.0
        self.thread = threading.Thread(target=self._manage, name="mic", daemon=True)

    # ---- lifecycle ----
    def start(self):
        self.thread.start()

    def close(self):
        with self.cond:
            self.closed = True
            for lis in self.listeners:
                lis.ended = True
            self.cond.notify_all()
        self._kill()

    # ---- listeners ----
    def subscribe(self):
        """A listener arrives (None: too many). Starts recording."""
        with self.cond:
            if len(self.listeners) >= int(self.cfg["max_clients"]):
                return None
            lis = _Listener(int(self.cfg["rate"]), self.generation)
            self.listeners.append(lis)
            self.cond.notify_all()
            return lis

    def unsubscribe(self, lis):
        with self.cond:
            if lis in self.listeners:
                self.listeners.remove(lis)
            if not self.listeners:
                self.idle_since = time.monotonic()
            self.cond.notify_all()

    def read(self, lis, timeout):
        """The listener's next audio (bytes), b'' after `timeout`, None when its stream has to end"""
        with self.cond:
            self.cond.wait_for(lambda: lis.chunks or lis.ended or self.closed, timeout)
            if lis.ended or self.closed:
                return None
            data = b"".join(lis.chunks)
            lis.chunks.clear()
            return data

    # ---- configuration / status ----
    def configure(self, params):
        new = dict(self.cfg)
        for k, v in params.items():
            if k not in self.EDITABLE:
                raise ValueError(f"unknown microphone setting {k!r} ({', '.join(self.EDITABLE)})")
            new[k] = v
        try:
            new["rate"] = int(new["rate"])
        except (TypeError, ValueError) as e:
            raise ValueError(f"microphone rate: {e}") from e
        if new["rate"] not in self.RATES:
            raise ValueError(f"microphone rate: one of {', '.join(map(str, self.RATES))}")
        new["enabled"], new["device"] = bool(new["enabled"]), str(new["device"] or "auto")
        with self.cond:
            if any(new[k] != self.cfg[k] for k in self.EDITABLE):
                self.generation += 1
                self.error = None
                for lis in self.listeners:  # their pages reconnect and learn the new rate
                    lis.ended = True
            self.cfg = new
            self.cond.notify_all()
        if self.state is not None:
            self.state.set("mic", {k: new[k] for k in self.EDITABLE})
        return self.status()

    def _camera_path(self):
        cam = self.camera
        dev = cam.cfg.get("device") if cam is not None else None
        if dev == "auto":
            from .camera import find_device
            try:
                return find_device()
            except OSError:
                return None
        return dev

    def devices(self):
        """Microphones to choose from (GET /api/mic/devices); which one 'auto' takes, which is the camera's"""
        inputs = list_inputs()
        cam_path = self._camera_path()
        best, cam = pick_input(inputs, cam_path), camera_usb(cam_path)
        for i in inputs:
            i["auto"] = best is not None and i["device"] == best["device"]
            i["camera"] = bool(cam) and i["usb"] == cam
        with self.cond:
            active, selected = (self.active or {}).get("device"), self.cfg["device"]
        return {"devices": inputs, "auto": best["device"] if best else None, "selected": selected, "active": active}

    def status(self):
        with self.cond:
            now = time.monotonic()
            age = now - self.last_chunk if self.last_chunk else None
            running = self.proc is not None or (self.active or {}).get("device") == "test"
            if not self.cfg["enabled"]:
                st = "off"
            elif self.error and not (age is not None and age < 1.0):
                st = "error"
            elif not self.listeners and not running:
                st = "idle"
            elif age is not None and age < 1.0:
                st = "live"
            else:
                st = "starting"
            level = self.peak if st == "live" else 0.0
            return {"state": st, "error": self.error, "clients": len(self.listeners), "active": self.active,
                    "level_db": round(20 * math.log10(level), 1) if level > 1e-5 else None,
                    "config": {k: self.cfg[k] for k in self.EDITABLE}}

    # ---- recording ----
    def _publish(self, chunk, gen):
        a = np.frombuffer(chunk, dtype="<i2")
        peak = float(np.abs(a.astype(np.int32)).max()) / 32768.0 if a.size else 0.0
        with self.cond:
            self.peak = max(peak, self.peak * 0.95)  # held peak, falls ~60 % per 0.4 s
            self.last_chunk = time.monotonic()
            self.error = None
            for lis in self.listeners:
                if lis.gen == gen:  # never old-rate audio for a listener of the new settings
                    lis.chunks.append(chunk)
            self.cond.notify_all()

    def _manage(self):
        while True:
            with self.cond:
                self.cond.wait_for(lambda: self.closed or (self.listeners and self.cfg["enabled"]))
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
                log.exception("microphone")
                self.error, failed = f"microphone: {e}", True
            finally:
                self._kill()
                reader, self._reader = self._reader, None
                if reader is not None:
                    reader.join(timeout=2.0)
                with self.cond:
                    self.active, self.peak = None, 0.0
            if failed:  # retry later (unplugged, busy ...), sooner when the configuration changes
                with self.cond:
                    self.cond.wait_for(lambda: self.closed or self.generation != gen, timeout=3.0)

    def _keep_running(self, gen, started):
        """Under self.cond"""
        if self.closed or self.generation != gen or not self.cfg["enabled"]:
            return False
        if not self.listeners and time.monotonic() - max(self.idle_since, started) > float(self.cfg["idle_stop_s"]):
            return False
        return True

    def _device(self, cfg):
        inputs = list_inputs()
        if cfg["device"] == "auto":
            best = pick_input(inputs, self._camera_path())
            if best is None:
                raise FileNotFoundError("no microphone found (a USB camera with a microphone, or a USB microphone)")
            return best["device"], best["name"]
        for i in inputs:
            if i["device"] == cfg["device"]:
                return i["device"], i["name"]
        raise FileNotFoundError(f"microphone {cfg['device']} not found")

    def _run_ffmpeg(self, cfg, gen):
        """True: stopped on purpose (no listeners, new configuration), False: failed"""
        if not self.ffmpeg:
            self.error = "ffmpeg is not installed (sudo apt install ffmpeg)"
            return False
        try:
            dev, name = self._device(cfg)
        except FileNotFoundError as e:
            self.error = str(e)
            return False
        rate = int(cfg["rate"])
        cmd = [self.ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin", "-fflags", "nobuffer",
               "-f", "alsa", "-channels", "1", "-sample_rate", str(rate), "-i", dev,
               "-ac", "1", "-ar", str(rate), "-f", "s16le", "-acodec", "pcm_s16le", "-flush_packets", "1", "pipe:1"]
        log.info("microphone: %s (%s) %d Hz", dev, name, rate)
        self.stderr.clear()
        proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        with self.cond:
            self.proc, self.active = proc, {"device": dev, "name": name, "rate": rate}
        threading.Thread(target=self._read_stderr, args=(proc,), daemon=True).start()
        reader = threading.Thread(target=self._read_pcm, args=(proc, rate, gen), daemon=True)
        self._reader = reader
        reader.start()
        started = time.monotonic()
        with self.cond:
            while True:
                if not self._keep_running(gen, started):
                    return True
                if proc.poll() is not None or not reader.is_alive():
                    break
                if self.last_chunk < started and time.monotonic() - started > 5.0:
                    self.error = "the microphone sends no sound"
                    return False
                self.cond.wait(0.5)
        reader.join(timeout=1.0)
        detail = " | ".join(self.stderr) or f"ffmpeg exited ({proc.returncode})"
        self.error = f"microphone stopped: {detail}"[:300]
        log.warning("%s", self.error)
        return False

    def _read_pcm(self, proc, rate, gen):
        size = int(rate * self.CHUNK_S) * 2
        try:
            while True:
                data = proc.stdout.read(size)
                if not data:
                    return
                if len(data) % 2:
                    data = data[:-1]
                if data:
                    self._publish(data, gen)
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
        """A short 880 Hz beep every second over a quiet 220 Hz hum, paced in real time"""
        rate = int(cfg["rate"])
        with self.cond:
            self.active = {"device": "test", "name": "test tone", "rate": rate}
        n = int(rate * self.CHUNK_S)
        pos = 0
        started = next_t = time.monotonic()
        while True:
            with self.cond:
                if not self._keep_running(gen, started):
                    return
            sec = np.arange(pos, pos + n) / rate
            x = 0.04 * np.sin(2 * np.pi * 220 * sec) + np.where(sec % 1.0 < 0.12, 0.3 * np.sin(2 * np.pi * 880 * sec), 0.0)
            self._publish((x * 32767).astype("<i2").tobytes(), gen)
            pos += n
            next_t += self.CHUNK_S
            delay = next_t - time.monotonic()
            if delay > 0:
                time.sleep(delay)
            else:
                next_t = time.monotonic()
