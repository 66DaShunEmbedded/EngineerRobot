"""
Media player: any ffmpeg input (file, URL, device) -> matrix frames + audio, one pair per stream packet.
Ported from led_test_er/Tools/media_stream/ws2812_stream.py (MediaSource / Visualizer).

One ffmpeg process: video -> stdout (rgb24, frame_w x frame_h, at the stream fps), audio -> local TCP
socket (f32le mono at the MCU rate). Files are decoded as fast as the bounded queues allow (the MCU's
audio clock paces everything through the credits); live inputs are resampled by up to +-2 % to follow
the MCU clock.
"""

import collections
import logging
import os
import re
import shutil
import socket
import subprocess
import threading

import numpy as np

log = logging.getLogger("erlink.media")

LIVE_SCHEMES = ("rtmp", "rtmps", "rtsp", "rtp", "srt", "udp", "tcp", "http", "https", "hls", "mms", "rist")


def find_ffmpeg(path=None):
    for cand in (path, os.environ.get("FFMPEG"), shutil.which("ffmpeg")):
        if cand and (os.path.isfile(cand) or shutil.which(cand)):
            return cand
    raise RuntimeError("ffmpeg not found (apt install ffmpeg, or set media.ffmpeg in config.json)")


def is_live(src, mode="auto"):
    if mode != "auto":
        return mode == "on"
    m = re.match(r"([a-zA-Z][a-zA-Z0-9+.-]*)://", src)
    return bool(m and m.group(1).lower() in LIVE_SCHEMES)


def probe(ffmpeg, src, input_opts=()):
    """-> (index of the first real video stream or None, number of audio streams, fps or None, duration s or None)"""
    p = subprocess.run([ffmpeg, "-hide_banner", *input_opts, "-i", src], capture_output=True, text=True,
                       errors="replace", timeout=60)
    v_count, v_index, audio, fps, duration = 0, None, 0, None, None
    for line in p.stderr.splitlines():
        d = re.search(r"Duration: (\d+):(\d+):([\d.]+)", line)
        if d:
            duration = int(d.group(1)) * 3600 + int(d.group(2)) * 60 + float(d.group(3))
        m = re.search(r"Stream #\d+:\d+[^:]*: (Video|Audio):(.*)", line)
        if not m:
            continue
        if m.group(1) == "Audio":
            audio += 1
            continue
        if v_index is None and "attached pic" not in m.group(2):  # mp3 cover art is not a video
            v_index = v_count
            f = re.search(r"([\d.]+) fps", m.group(2)) or re.search(r"([\d.]+) tbr", m.group(2))
            fps = float(f.group(1)) if f else None
        v_count += 1
    if v_index is None and audio == 0:
        err = "\n".join(p.stderr.splitlines()[-3:])
        raise RuntimeError(f"no audio or video stream in {src!r}: {err}")
    return v_index, audio, fps, duration


class Visualizer:
    """Audio-only media: log spectrum bars on the matrix (one column band each)"""

    def __init__(self, w, h, fs):
        self.w, self.h = w, h
        self.n_fft = 2048
        self.window = np.hanning(self.n_fft).astype(np.float32)
        self.hist = np.zeros(self.n_fft, dtype=np.float32)
        freqs = np.fft.rfftfreq(self.n_fft, 1.0 / fs)
        edges = np.geomspace(60.0, min(12000.0, fs / 2 - 1), w + 1)
        self.bands = []
        for i in range(w):
            a = int(np.searchsorted(freqs, edges[i]))
            self.bands.append((a, max(int(np.searchsorted(freqs, edges[i + 1])), a + 1)))
        self.level = np.zeros(w, dtype=np.float32)
        self.peak = 1e-3
        colors = np.zeros((h, 3), dtype=np.uint8)
        for y in range(h):
            t = 1.0 - y / max(1, h - 1)  # top red, bottom green
            colors[y] = (int(255 * min(1.0, 2 * t)), int(255 * min(1.0, 2 * (1 - t))), 40)
        self.colors = colors

    def frame(self, x):
        self.hist = np.concatenate((self.hist, x))[-self.n_fft:]
        spec = np.abs(np.fft.rfft(self.hist * self.window))
        mags = np.array([spec[a:b].mean() for a, b in self.bands], dtype=np.float32)
        self.peak = max(self.peak * 0.995, float(mags.max()), 1e-3)
        lvl = np.clip(np.log10(1 + 9 * mags / self.peak), 0, 1) * self.h
        self.level = np.maximum(lvl, self.level - 0.6)
        rows = np.arange(self.h)[:, None]
        lit = (self.h - rows) <= (self.level[None, :] + 0.5)  # h x w
        img = np.where(lit[:, :, None], self.colors[:, None, :], 0).astype(np.uint8)
        return img.tobytes()


class MediaPlayer:
    def __init__(self, source, cfg, frame_w, frame_h, fs_hz, n, fps, loop=False, want_video=True,
                 want_audio=True, live="auto"):
        self.source = source
        self.cfg = cfg
        self.fw, self.fh = frame_w, frame_h
        self.fs = fs_hz
        self.n = n
        self.fps = fps  # Fraction: fs / n
        self.loop = loop
        self.live = is_live(source, live)
        self.ffmpeg = find_ffmpeg(cfg.get("ffmpeg"))
        self.proc = None
        self.frame_size = frame_w * frame_h * 3
        self.video_q = collections.deque()
        self.audio_buf = np.zeros(0, dtype=np.float32)
        self.cv = threading.Condition()
        self.max_frames = max(8, int(float(fps) * 4))  # ~4 s ahead, ffmpeg keeps video and audio close
        self.max_audio = int(fs_hz * 4)
        self.last_frame = bytes(self.frame_size)
        self.ratio = 1.0
        self.integ = 0.0
        self.dropped = 0
        self.frames_out = 0
        self.error = None

        hw = cfg.get("hwaccel", "none")
        in_opts = ["-hwaccel", hw] if hw and hw != "none" else []
        if self.live:
            in_opts += ["-fflags", "nobuffer"]
        self.v_index, self.n_audio, self.src_fps, self.duration = probe(self.ffmpeg, source, in_opts)
        self.has_video = self.v_index is not None and want_video
        self.has_audio = self.n_audio > 0 and want_audio
        self.video_eof = not self.has_video
        self.audio_eof = not self.has_audio
        self.visualizer = (Visualizer(frame_w, frame_h, fs_hz)
                           if not self.has_video and self.has_audio and cfg.get("visualizer", True) else None)

        filters, maps, sock = [], [], None
        if self.has_video:
            fit = cfg.get("fit", "crop")
            scale = {"crop": f"scale={self.fw}:{self.fh}:force_original_aspect_ratio=increase:flags=area,"
                             f"crop={self.fw}:{self.fh}",
                     "pad": f"scale={self.fw}:{self.fh}:force_original_aspect_ratio=decrease:flags=area,"
                            f"pad={self.fw}:{self.fh}:(ow-iw)/2:(oh-ih)/2:black",
                     "stretch": f"scale={self.fw}:{self.fh}:flags=area"}[fit]
            chain = [f"fps={fps.numerator}/{fps.denominator}", scale]  # drop frames before scaling
            sat = float(cfg.get("saturation", 1.3))
            if sat != 1.0:
                chain.append(f"eq=saturation={sat}")
            chain.append("format=rgb24")
            filters.append(f"[0:v:{self.v_index}]" + ",".join(chain) + "[v]")
            maps += ["-map", "[v]", "-flush_packets", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"]
        if self.has_audio:
            tracks = "".join(f"[0:a:{t}]" for t in range(self.n_audio))
            chain = [f"amix=inputs={self.n_audio}:duration=longest:normalize=1" if self.n_audio > 1 else "anull"]
            if cfg.get("normalize", False):
                chain.append("dynaudnorm=f=150:g=15")
            chain.append(f"aresample={fs_hz}:async=1:first_pts=0")
            chain.append(f"aformat=sample_fmts=flt:sample_rates={fs_hz}:channel_layouts=mono")
            filters.append(tracks + ",".join(chain) + "[a]")
            sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            sock.bind(("127.0.0.1", 0))
            sock.listen(1)
            port = sock.getsockname()[1]
            maps += ["-map", "[a]", "-flush_packets", "1", "-c:a", "pcm_f32le", "-f", "f32le",
                     f"tcp://127.0.0.1:{port}"]
        if not filters:
            raise RuntimeError("nothing to play (no video / audio wanted)")

        loop_opts = ["-stream_loop", "-1"] if loop and not self.live else []
        cmd = [self.ffmpeg, "-hide_banner", "-loglevel", cfg.get("ffmpeg_log", "error"), "-nostdin", *loop_opts,
               *in_opts, "-i", source, "-filter_complex", ";".join(filters), *maps]
        log.debug("ffmpeg: %s", subprocess.list2cmdline(cmd))
        self.proc = subprocess.Popen(cmd, stdout=subprocess.PIPE if self.has_video else subprocess.DEVNULL,
                                     stdin=subprocess.DEVNULL)
        if self.has_video:
            threading.Thread(target=self._read_video, name="media-video", daemon=True).start()
        if self.has_audio:
            threading.Thread(target=self._read_audio, args=(sock,), name="media-audio", daemon=True).start()

    # ---- reader threads ----
    def _read_video(self):
        f = self.proc.stdout
        size = self.frame_size
        while True:
            frame = f.read(size)
            if len(frame) < size:
                break
            with self.cv:
                while len(self.video_q) >= self.max_frames and not self.live and self.proc is not None:
                    self.cv.wait(0.5)
                self.video_q.append(frame)
                if self.live and len(self.video_q) > self.max_frames:
                    self.video_q.popleft()
                    self.dropped += 1
                self.cv.notify_all()
        with self.cv:
            self.video_eof = True
            self.cv.notify_all()

    def _read_audio(self, sock):
        sock.settimeout(30)
        try:
            conn, _ = sock.accept()
        except OSError:
            conn = None
        sock.close()
        pending = b""
        while conn is not None:
            try:
                data = conn.recv(65536)
            except OSError:
                break
            if not data:
                break
            data = pending + data
            cut = len(data) - len(data) % 4
            pending = data[cut:]
            samples = np.frombuffer(data[:cut], dtype=np.float32)
            with self.cv:
                while len(self.audio_buf) >= self.max_audio and not self.live and self.proc is not None:
                    self.cv.wait(0.5)
                self.audio_buf = np.concatenate((self.audio_buf, samples))
                if self.live and len(self.audio_buf) > self.max_audio:
                    self.audio_buf = self.audio_buf[-self.max_audio:]
                self.cv.notify_all()
        with self.cv:
            self.audio_eof = True
            self.cv.notify_all()

    # ---- one packet ----
    def next(self, timeout=0.5):
        """-> (rgb frame or None, float32 audio of n samples or None), or None at the end.
        'not ready yet' (decoder still starting) is reported as (None, None)."""
        n = self.n
        with self.cv:
            if self.live and self.has_audio:
                self._follow_clock()
            need = round(n * self.ratio) if self.live else n
            v_ok = (not self.has_video) or bool(self.video_q) or (self.live and self.has_audio)
            a_ok = (not self.has_audio) or len(self.audio_buf) >= need
            if not (v_ok and a_ok):
                self.cv.wait(timeout)
                v_ok = (not self.has_video) or bool(self.video_q) or (self.live and self.has_audio)
                a_ok = (not self.has_audio) or len(self.audio_buf) >= need
            if not (v_ok and a_ok):
                v_end = self.has_video and self.video_eof and not self.video_q
                a_end = self.has_audio and self.audio_eof and len(self.audio_buf) < need
                if v_end or a_end:
                    if a_end and not v_end and len(self.audio_buf):
                        pass  # last partial audio chunk, padded below
                    else:
                        return None
                else:
                    return None, None  # not ready: the caller keeps the stream going with the idle content
            chunk = None
            if self.has_audio:
                take = min(need, len(self.audio_buf))
                chunk = self.audio_buf[:take]
                self.audio_buf = self.audio_buf[take:]
                if take < need:
                    chunk = np.concatenate((chunk, np.zeros(need - take, dtype=np.float32)))
            frame = None
            if self.has_video:
                if self.video_q:
                    frame = self.video_q.popleft()
                    if self.live:  # keep the video close to the audio clock
                        target = max(2, round(float(self.cfg.get("live_buffer", 0.3)) * float(self.fps)))
                        while len(self.video_q) > 2 * target:
                            self.video_q.popleft()
                            self.dropped += 1
                    self.last_frame = frame
                else:
                    frame = self.last_frame  # live: repeat
            self.cv.notify_all()
        if chunk is not None and len(chunk) != n:
            src = chunk
            pos = np.linspace(0, len(src) - 1, n, dtype=np.float32)
            chunk = np.interp(pos, np.arange(len(src), dtype=np.float32), src).astype(np.float32)
        if self.visualizer is not None and chunk is not None:
            frame = self.visualizer.frame(chunk)
        self.frames_out += 1
        return frame, chunk

    def _follow_clock(self):
        # PC-side backlog above the target: the MCU is slower than the source -> eat a bit more per packet
        live_buffer = float(self.cfg.get("live_buffer", 0.3))
        backlog = len(self.audio_buf) / self.fs
        err = backlog - live_buffer
        dt = self.n / self.fs
        self.integ = max(-5.0, min(5.0, self.integ + err * dt))
        self.ratio = 1.0 + max(-0.02, min(0.02, 0.02 * err + 0.004 * self.integ))
        if backlog > 4 * live_buffer + 0.5:  # burst after a network stall: skip ahead
            drop = int((backlog - live_buffer) * self.fs)
            self.audio_buf = self.audio_buf[drop:]
            self.dropped += 1

    def position_s(self):
        return self.frames_out * self.n / self.fs

    def close(self):
        proc, self.proc = self.proc, None
        if proc is not None and proc.poll() is None:
            proc.kill()
            try:
                proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                pass
        with self.cv:
            self.video_eof = self.audio_eof = True
            self.cv.notify_all()
