"""
Audio for the MCU buzzer: clips (startup sound, effects) + the media player's audio are mixed here and
converted to PWM duty values (0..pwm_top) at the MCU sample rate (36 kHz).

Duty 0 is "buzzer off": with nothing playing the output is 0 (no idle current, no hiss). When sound
starts, the DC level ramps up to the center duty in a few ms (and back down after), so it does not pop.
"""

import logging
import os
import subprocess
import threading
import time

import numpy as np

log = logging.getLogger("erlink.audio")


class Clip:
    """One-shot sound, float32 samples in -1..1 at the session rate"""

    def __init__(self, samples, gain=1.0, name="clip", expires=None):
        self.data = np.asarray(samples, dtype=np.float32)
        self.gain = float(gain)
        self.name = name
        self.pos = 0
        self.expires = expires  # monotonic time: dropped if it has not started by then

    @property
    def done(self):
        return self.pos >= len(self.data)

    def read(self, n):
        chunk = self.data[self.pos:self.pos + n]
        self.pos += len(chunk)
        return chunk * self.gain if self.gain != 1.0 else chunk


class Mixer:
    def __init__(self, volume=1.0, duty_center=0.5, ramp_ms=15.0):
        self.lock = threading.Lock()
        self.clips = []
        self.volume = float(volume)
        self.duty_center = float(duty_center)
        self.ramp_ms = float(ramp_ms)
        self.muted = False
        self.rate = 36000
        self.pwm_top = 250
        self.dc = 0.0  # current DC level (duty units)
        self.peak = 0.0

    def configure(self, rate_hz, pwm_top):
        with self.lock:
            self.rate = int(rate_hz)
            self.pwm_top = int(pwm_top)
            self.dc = 0.0

    def play(self, clip):
        with self.lock:
            self.clips.append(clip)

    def stop(self, name=None):
        with self.lock:
            self.clips = [c for c in self.clips if name is not None and c.name != name]

    def playing(self):
        with self.lock:
            return [c.name for c in self.clips]

    def render(self, n, media=None, media_gain=1.0):
        """-> n duty bytes for one packet. media: float32 array (n) from the media player, or None"""
        now = time.monotonic()
        with self.lock:
            self.clips = [c for c in self.clips if not (c.pos == 0 and c.expires is not None and now > c.expires)]
            active = bool(self.clips) or media is not None
            if not active and self.dc <= 0.0:
                self.peak = 0.0
                return bytes(n)
            mix = np.zeros(n, dtype=np.float32)
            if media is not None:
                m = media[:n]
                mix[:len(m)] += m * media_gain
            for c in self.clips:
                chunk = c.read(n)
                mix[:len(chunk)] += chunk
            self.clips = [c for c in self.clips if not c.done]
            gain = 0.0 if self.muted else self.volume
            if gain != 1.0:
                mix *= gain
            np.clip(mix, -1.0, 1.0, out=mix)
            self.peak = float(np.abs(mix).max()) if n else 0.0

            center = self.duty_center * self.pwm_top
            swing = min(center, self.pwm_top - center)
            target = center if active else 0.0
            step = center / max(1.0, self.ramp_ms * self.rate / 1000.0)
            k = np.arange(1, n + 1, dtype=np.float32) * step
            if target >= self.dc:
                dc = np.minimum(self.dc + k, target)
            else:
                dc = np.maximum(self.dc - k, target)
            self.dc = float(dc[-1]) if n else self.dc
            scale = dc / center if center > 0 else dc
            duty = dc + mix * swing * scale
            return np.clip(np.rint(duty), 0, self.pwm_top).astype(np.uint8).tobytes()


def chime(rate, notes=(1046.5, 1318.5, 1568.0, 2093.0), step=0.11, decay=0.22, length=0.95, level=0.85):
    """Default startup sound: a rising four note chime (C6 E6 G6 C7), ~1 s"""
    t = np.arange(int(rate * length), dtype=np.float32) / rate
    out = np.zeros_like(t)
    for i, f in enumerate(notes):
        tt = t - i * step
        on = tt >= 0
        x = tt[on]
        env = np.exp(-x / decay) * (1.0 - np.exp(-x / 0.004))
        out[on] += env * (np.sin(2 * np.pi * f * x) + 0.25 * np.sin(4 * np.pi * f * x))
    peak = float(np.abs(out).max()) or 1.0
    fade = np.minimum(1.0, (t[-1] - t) / 0.05)  # no click at the end
    return (out / peak * level * fade).astype(np.float32)


_clip_cache = {}


def load_clip(path, rate, ffmpeg="ffmpeg", max_seconds=30.0):
    """Decode any ffmpeg readable file to float32 mono at `rate`. Cached by path + mtime + rate."""
    st = os.stat(path)
    key = (os.path.abspath(path), st.st_mtime, rate)
    if key in _clip_cache:
        return _clip_cache[key]
    cmd = [ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin", "-i", path, "-t", str(max_seconds),
           "-ac", "1", "-ar", str(int(rate)), "-f", "f32le", "pipe:1"]
    p = subprocess.run(cmd, capture_output=True, timeout=60)
    if p.returncode != 0:
        raise RuntimeError(f"ffmpeg failed on {path}: {p.stderr.decode(errors='replace')[-300:]}")
    samples = np.frombuffer(p.stdout, dtype=np.float32).copy()
    _clip_cache[key] = samples
    return samples
