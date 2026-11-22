"""
Engine: owns the MCU link.

- Keeps one stream running whenever the MCU is up: every packet carries one matrix frame (only flagged
  for refresh when it changed), the audio that plays during it, and queued commands (side area). The
  MCU's audio clock paces everything through the credits (STATUS).
- Detects MCU (re)boots from INFO (new boot_id / uptime going backwards) -> startup sound.
- Keeps the LED strip configuration in sync (INFO.strip_crc), sends it again after an MCU reboot.
- Collects the debug channel (watch variables, logs, task stats) into the DebugStore.
- Display content: temporary scene (text / score message) > media video > idle scene, plus the clamp state
  in the top-left corner (except while media plays).
- Owns the match score board (score.py) and the USB camera (camera.py) for the dashboard.
"""

import logging
import os
import threading
import time
from collections import deque
from fractions import Fraction

from . import protocol as P
from .audio import Clip, Mixer, chime, load_clip
from .camera import Camera
from .config import resolve
from .debugstore import DebugStore
from .link import SerialLink
from .matrix import Encoder, Layout, Scene, make_scene, parse_color
from .media import MediaPlayer, find_ffmpeg
from .mic import Microphone
from .score import ScoreBoard
from .strip import StripConfig

log = logging.getLogger("erlink.engine")

LED_SLOT_S = 30e-6     # one WS2812 LED on the wire
LED_RESET_S = 400e-6   # reset gap + margin (same check as the MCU)


class Session:
    def __init__(self, packet_size, led_bytes, n, side_max, rate_mhz, pwm_top, started):
        self.packet_size = packet_size
        self.led_bytes = led_bytes
        self.n = n
        self.side_max = side_max
        self.rate_mhz = rate_mhz
        self.rate_hz = round(rate_mhz / 1000.0)
        self.pwm_top = pwm_top
        self.fps = Fraction(rate_mhz, 1000 * n)
        self.started = started

    def describe(self):
        return {"packet_size": self.packet_size, "led_bytes": self.led_bytes, "audio_samples": self.n,
                "side_max": self.side_max, "rate_hz": self.rate_mhz / 1000.0, "pwm_top": self.pwm_top,
                "fps": round(float(self.fps), 3)}


class Engine:
    def __init__(self, cfg, state):
        self.cfg = cfg
        self.state = state
        self.cv = threading.Condition()
        self.stop_evt = threading.Event()
        self.debug = DebugStore(log_lines=cfg["debug"]["log_lines"])
        ff = str(cfg["media"].get("ffmpeg") or "ffmpeg")
        try:
            self.ffmpeg = find_ffmpeg(resolve(ff) if ("/" in ff or "\\" in ff) else ff)
        except RuntimeError as e:
            log.warning("%s: media playback and sound files disabled, built-in sounds only", e)
            self.ffmpeg = None
        cfg["media"]["ffmpeg"] = self.ffmpeg

        # match score (dashboard), shown on the display by the "score" scene
        self.score = ScoreBoard(state, on_change=lambda snap: self.debug.publish("score", snap))

        # matrix
        mcfg = cfg["matrix"]
        self.layout = Layout(mcfg)
        self.encoder = Encoder(self.layout, mcfg["gamma"], state.get("brightness", mcfg["brightness"]),
                               mcfg["max_brightness"], mcfg["current_limit_a"])
        self.font = mcfg.get("font")
        self.scene = Scene(self.layout)
        try:
            self.scene = self._make_scene(state.get("scene", cfg["scene"]))
        except (ValueError, RuntimeError, OSError) as e:
            log.warning("idle scene: %s", e)
        self.overlay = None   # temporary scene (text / score message) over media video and the idle scene
        self.last_rgb = None  # last frame sent, before gamma / brightness (preview)
        self.matrix_current_a = 0.0
        ci = mcfg["clamp_indicator"]
        self.clamp_size = max(1, int(ci.get("size", 3)))
        self.clamp_colors = {k: (bytes(parse_color(ci[k])) if ci.get(k) else None)
                             for k in ("open", "moving", "closed", "offline")}
        self.clamp_indicator = bool(state.get("clamp_indicator", ci.get("enabled", True)))

        # USB camera and microphone for the pages (each runs only while somebody watches / listens)
        self.camera = Camera(cfg["camera"], self.ffmpeg, state)
        self.mic = Microphone(cfg["mic"], self.ffmpeg, state, camera=self.camera)

        # audio
        acfg = cfg["audio"]
        self.mixer = Mixer(state.get("volume", acfg["volume"]), acfg["duty_center"], acfg["ramp_ms"])
        self.mixer.muted = bool(state.get("muted", False))
        self.startup_cache = {}

        # strip
        self.strip = StripConfig(state.get("strip") or cfg["strip"] or None)
        self.strip_custom = bool(state.get("strip") or cfg["strip"])  # else keep the MCU's own default
        self.strip_sent_at = 0.0

        # MCU state (updated by the link thread)
        self.cmd_q = deque()  # command frames for the MCU: IDLE -> sent directly, streaming -> side areas
        self.mcu = None
        self.mcu_seen = 0.0
        self.boot_id = None
        self.last_uptime = 0
        self.boots = 0
        self.ack = None
        self.ack_time = 0.0
        self.rejected = None
        self.reset_reason = None
        self.consumed16 = 0
        self.mcu_underruns = 0
        self.mcu_matrix_skips = 0
        self.vars_sig = None
        self.desc_asked = 0.0
        self.proto_warned = False
        self.debug_period = int(cfg["debug"]["period_ms"])

        # stream
        self.session = None
        self.streaming = False
        self.stats = {"streams": 0, "packets": 0, "frames": 0, "credit_wait_max_ms": 0.0, "fps": 0.0,
                      "last_stop": None}

        # media
        self.media_lock = threading.Lock()
        self.player = None
        self.player_info = None
        self.media_request = None

        scfg = cfg["serial"]
        self.link = SerialLink(scfg["port"], scfg["baud"], self._on_message, self._on_link_state,
                               scfg.get("fallback_ports", []))
        self.thread = threading.Thread(target=self._run, name="pump", daemon=True)

    # =================================================================================================
    # lifecycle
    # =================================================================================================
    def start(self):
        self.link.start()
        self.thread.start()
        self.camera.start()
        self.mic.start()
        threading.Thread(target=self._startup_samples, args=(36000,), daemon=True).start()  # warm the cache

    def shutdown(self):
        self.stop_evt.set()
        with self.cv:
            self.cv.notify_all()
        self.thread.join(timeout=3.0)  # the pump ends the stream with an END packet
        self.stop_media()
        self.camera.close()
        self.mic.close()
        self.link.close()

    # =================================================================================================
    # MCU messages (link thread)
    # =================================================================================================
    def _on_link_state(self, connected):
        with self.cv:
            if not connected:
                self.mcu = None
            self.cv.notify_all()
        self.debug.add_event("link", connected=connected, port=self.link.port_in_use)

    def _on_message(self, t, p):
        if t == P.MSG_VARS:
            first, count, _, uptime = P.VARS_HDR.unpack_from(p)
            body = p[P.VARS_HDR.size:]
            self.debug.set_values(first, [body[i * 4:i * 4 + 4] for i in range(min(count, len(body) // 4))],
                                  uptime)
            return
        if t == P.MSG_LOG:
            level, _, seq, uptime = P.LOG_HDR.unpack_from(p)
            self.debug.add_log(level, seq, uptime, p[P.LOG_HDR.size:].decode("utf-8", "replace"))
            return
        if t == P.MSG_VAR_DESC:
            index, vtype, count, _ = P.VAR_DESC.unpack_from(p)
            self.debug.set_desc(index, vtype, count, p[P.VAR_DESC.size:].decode("utf-8", "replace"))
            return
        if t == P.MSG_TASKS:
            self.debug.set_tasks(P.decode_tasks(p))
            return
        if t == P.MSG_EVENT:
            kind, value, vin, uptime = P.EVENT.unpack_from(p)
            if kind == P.EVENT_POWER:
                self.debug.add_event("power", state=P.POWER_NAMES.get(value, value), vin_mv=vin, uptime_ms=uptime)
                log.info("MCU input power: %s (%.1f V)", P.POWER_NAMES.get(value, value), vin / 1000.0)
            else:
                self.debug.add_event("mcu_event", kind=kind, value=value, vin_mv=vin, uptime_ms=uptime)
            return

        with self.cv:
            if t == P.MSG_INFO:
                self._on_info(P.decode_info(p))
            elif t == P.MSG_ACK:
                self.ack = P.ACK.unpack_from(p)
                self.ack_time = time.monotonic()
            elif t == P.MSG_STATUS:
                consumed, under, _state, skips = P.STATUS.unpack_from(p)
                if self.streaming:
                    # credits only move forward (mod 2^16): a late, older STATUS must not take one back
                    if (consumed - self.consumed16) & 0xFFFF < 0x8000:
                        self.consumed16 = consumed
                    self.mcu_underruns, self.mcu_matrix_skips = under, skips
            elif t == P.MSG_RESET:
                reason, a, b = P.RESET.unpack_from(p)
                if reason == P.RESET_CONFIG:
                    self.rejected = (a, b)
                elif self.streaming:
                    self.reset_reason = reason
                if reason != P.RESET_END:
                    self.debug.add_event("stream_reset", reason=P.RESET_NAMES.get(reason, reason), a=a, b=b)
            self.cv.notify_all()

    def _on_info(self, info):
        """Under self.cv"""
        now = time.monotonic()
        prev = self.mcu
        first = self.boot_id is None
        new_boot = (not first) and (info["boot_id"] != self.boot_id or info["uptime_ms"] + 2000 < self.last_uptime)
        self.boot_id, self.last_uptime = info["boot_id"], info["uptime_ms"]
        self.mcu, self.mcu_seen = info, now

        if info["proto"] != P.PROTO_VERSION:
            if not self.proto_warned:
                self.proto_warned = True
                log.error("MCU speaks protocol %d, this is %d: update the firmware or the Pi code",
                          info["proto"], P.PROTO_VERSION)
                self.debug.add_event("protocol_mismatch", mcu=info["proto"], pi=P.PROTO_VERSION)
            return
        self.strip.led_count = info["strip_leds"] or self.strip.led_count

        scfg = self.cfg["startup"]
        if first or new_boot:
            self.boots += 1
            self.vars_sig = None
            log.info("MCU %s: boot %04x, up %.1f s, reset %s, input %s %.1f V", "boot" if new_boot else "found",
                     info["boot_id"], info["uptime_ms"] / 1000.0, "+".join(info["reset_causes"]) or "-",
                     info["power_name"], info["vin_mv"] / 1000.0)
            self.debug.add_event("boot", boot_id=info["boot_id"], uptime_ms=info["uptime_ms"],
                                 reset=info["reset_causes"], first_contact=first)
            fresh = new_boot or info["uptime_ms"] <= scfg["max_mcu_uptime_s"] * 1000
            if fresh and scfg["on_boot"]:
                self._startup_sound("boot")
        elif prev is not None and scfg["on_power"]:
            # input power came back while the MCU kept running (USB powered): the relay closed again
            if (info["power_events"] > prev["power_events"] and info["uptime_ms"] > 3000
                    and prev["power_state"] in (P.POWER_OFF, P.POWER_FAIL)):
                self._startup_sound("power")

        # debug channel: (re)read the variable names when they changed
        if info["vars_sig"] != self.vars_sig:
            self.vars_sig = info["vars_sig"]
            self.debug.reset_vars()
            self.desc_asked = 0.0
        if info["vars_count"] and self.debug.missing_desc() and now - self.desc_asked > 2.0:
            self.desc_asked = now
            self.cmd_q.append(P.debug_config(self.debug_period, send_desc=True))

        # strip: the MCU has another configuration (reboot, lost command) -> send ours
        if self.strip_custom and info["strip_crc"] != self.strip.crc() and now - self.strip_sent_at > 1.0:
            self.strip_sent_at = now
            self.cmd_q.extend(self.strip.commands())

    # =================================================================================================
    # startup sound
    # =================================================================================================
    def _startup_samples(self, rate):
        if rate in self.startup_cache:
            return self.startup_cache[rate]
        path = resolve(self.cfg["startup"].get("sound"))
        samples = None
        if path and os.path.isfile(path) and self.ffmpeg:
            try:
                samples = load_clip(path, rate, self.ffmpeg)
            except (RuntimeError, OSError) as e:
                log.warning("startup sound %s: %s, using the built-in chime", path, e)
        if samples is None:
            samples = chime(rate)
        self.startup_cache[rate] = samples
        return samples

    def _startup_sound(self, reason):
        rate = round((self.mcu or {}).get("rate_hz") or 36000)

        def play():
            samples = self._startup_samples(rate)
            self.mixer.stop("startup")
            self.mixer.play(Clip(samples, self.cfg["startup"]["volume"], "startup",
                                 expires=time.monotonic() + 5.0))
            log.info("startup sound (%s)", reason)

        threading.Thread(target=play, daemon=True).start()  # never block the link thread (ffmpeg decode)
        self.debug.add_event("startup_sound", reason=reason)

    # =================================================================================================
    # stream pump
    # =================================================================================================
    def _mcu_waiting(self):
        m = self.mcu
        return (self.link.connected and m is not None and m["proto"] == P.PROTO_VERSION
                and m["state"] == P.STATE_IDLE and time.monotonic() - self.mcu_seen < 0.35)

    def _send_queued_commands(self):
        while True:
            with self.cv:
                if not self.cmd_q:
                    return
                frame = self.cmd_q.popleft()
            if not self.link.write(frame):
                return

    def _run(self):
        while not self.stop_evt.is_set():
            with self.cv:
                self.cv.wait_for(lambda: self.stop_evt.is_set() or self._mcu_waiting(), timeout=0.2)
                waiting = self._mcu_waiting()
            if self.stop_evt.is_set():
                break
            if not waiting:
                continue  # MCU off, or still in an old stream: commands wait (they would corrupt packets)
            self._send_queued_commands()  # IDLE: commands go out on their own
            if not self.cfg["stream"]["enabled"]:
                continue
            s = self._handshake()
            if s is None:
                time.sleep(0.3)
                continue
            try:
                self._stream(s)
            except Exception:  # noqa: BLE001 - keep the daemon alive, the MCU times out and we resync
                log.exception("stream failed")
                time.sleep(0.5)

    def _handshake(self):
        info = self.mcu
        if info is None:
            return None
        scfg = self.cfg["stream"]
        rate_mhz, pwm_top, max_packet = info["rate_mhz"], info["pwm_top"], info["max_packet"]
        rate_hz = rate_mhz / 1000.0
        side = max(0, min(int(scfg["side_max"]), info["side_max"]))
        led_bytes = info["matrix_leds"] * 3
        if info["matrix_leds"] != self.layout.count:
            log.error("MCU matrix has %d LEDs, layout here is %dx%d: streaming audio only",
                      info["matrix_leds"], self.layout.width, self.layout.height)
            led_bytes = 0
        n = round(rate_hz / max(1.0, float(scfg["fps"])))
        n = min(n, max_packet - P.PKT_HDR_SIZE - side - led_bytes)
        if led_bytes:  # the frame must be off the wire within one packet (the MCU checks it too)
            n = max(n, int(rate_hz * (info["matrix_leds"] * LED_SLOT_S + LED_RESET_S)) + 1)
        size = P.PKT_HDR_SIZE + side + led_bytes + n
        if n < 16 or size > max_packet:
            log.error("no valid stream: %d samples, %d B packet (MCU max %d)", n, size, max_packet)
            return None

        cmd = P.stream_start(size, led_bytes, n, side)
        for _ in range(5):
            with self.cv:
                self.ack = None
                self.rejected = None
            time.sleep(0.003)  # let the MCU parse what came before
            if not self.link.write(cmd):
                return None
            with self.cv:
                self.cv.wait_for(lambda: self.ack is not None or self.rejected is not None or self.stop_evt.is_set(),
                                 timeout=0.3)
                ack, rejected = self.ack, self.rejected
            if rejected is not None:
                log.error("MCU rejected the stream: %d B packet, %d LED bytes", *rejected)
                return None
            if ack is not None:
                s = Session(ack[0], ack[1], ack[2], ack[3], ack[5], ack[4], self.ack_time)
                log.info("stream: %d B packets, %d samples @ %.1f Hz, %.2f fps, side %d B, link %.0f %% busy",
                         s.packet_size, s.n, s.rate_mhz / 1000.0, float(s.fps), s.side_max,
                         s.packet_size * 10 * float(s.fps) / P.BAUD * 100)
                return s
            if self.stop_evt.is_set() or not self._mcu_waiting():
                return None
        log.warning("no ACK for STREAM_START (Pi TX -> MCU RX wire?)")
        return None

    def _take_side(self, side_max):
        out = b""
        with self.cv:
            while self.cmd_q and len(out) + len(self.cmd_q[0]) <= side_max:
                out += self.cmd_q.popleft()
            if self.cmd_q and len(self.cmd_q[0]) > side_max and not out:
                log.error("command of %d B does not fit the %d B side area, dropped", len(self.cmd_q[0]), side_max)
                self.cmd_q.popleft()
        return out

    def _stream(self, s):
        self.session = s
        self.mixer.configure(s.rate_hz, s.pwm_top)
        with self.cv:
            self.consumed16 = 0
            self.mcu_underruns = 0
            self.reset_reason = None
            self.streaming = True
        self.stats["streams"] += 1
        self._check_player(s)
        self._start_requested_media()
        refresh_s = float(self.cfg["stream"]["frame_refresh_s"])
        sent = 0
        last_wire, last_frame_t, last_skips = None, 0.0, None
        fps_t, fps_n = time.monotonic(), 0
        why = "stopped"
        try:
            while True:
                end = self.stop_evt.is_set()
                now = time.monotonic()

                # ---- build the next packet first, so it leaves the moment a buffer is free ----
                frame, audio, gain = self._next_media()
                frame = self._compose(now, frame)
                self.last_rgb = frame
                flags = P.PKT_FLAG_END if end else 0
                wire = b""
                if s.led_bytes:
                    wire = self.encoder.encode(frame)
                    skips = self.mcu_matrix_skips
                    if wire != last_wire or now - last_frame_t >= refresh_s or skips != last_skips:
                        flags |= P.PKT_FLAG_FRAME
                        last_wire, last_frame_t, last_skips = wire, now, skips
                        self.stats["frames"] += 1
                        self.matrix_current_a = self.encoder.estimate_current_a(wire)
                duty = self.mixer.render(s.n, audio, gain)
                side = self._take_side(s.side_max)
                pkt = b"".join((P.packet_header(sent, flags, len(side)), side, bytes(s.side_max - len(side)), wire,
                                duty))

                # ---- wait for a free buffer (credit) ----
                t0 = time.monotonic()
                with self.cv:
                    while True:
                        if self.reset_reason is not None:
                            why = "MCU reset: " + P.RESET_NAMES.get(self.reset_reason, str(self.reset_reason))
                            break
                        if not self.link.connected:
                            why = "link lost"
                            break
                        m = self.mcu
                        if m is not None and m["state"] == P.STATE_IDLE and self.mcu_seen > s.started:
                            why = "MCU went idle"
                            break
                        consumed = sent - ((sent - self.consumed16) & 0xFFFF)
                        if sent < consumed + 2:
                            why = None
                            break
                        if time.monotonic() - t0 > 1.0:
                            why = "no credit for 1 s"
                            break
                        self.cv.wait(0.05)
                if why is not None:
                    return
                wait_ms = (time.monotonic() - t0) * 1000.0
                if wait_ms > self.stats["credit_wait_max_ms"]:
                    self.stats["credit_wait_max_ms"] = round(wait_ms, 1)

                if not self.link.write(pkt):
                    why = "write failed"
                    return
                sent += 1
                self.stats["packets"] += 1
                fps_n += 1
                if now - fps_t >= 1.0:
                    self.stats["fps"] = round(fps_n / (now - fps_t), 2)
                    fps_t, fps_n = now, 0
                if end:
                    with self.cv:  # let the MCU play it out (it goes IDLE and blanks the matrix)
                        self.cv.wait_for(lambda: self.reset_reason is not None or not self.link.connected,
                                         timeout=1.5)
                    why = "end of stream"
                    return
        finally:
            with self.cv:
                self.streaming = False
                self.session = None
            self.stats["last_stop"] = why
            if why and why not in ("stopped", "end of stream"):
                log.warning("stream stopped: %s", why)
            elif why:
                log.info("stream stopped: %s", why)

    # =================================================================================================
    # display content
    # =================================================================================================
    def _make_scene(self, params):
        return make_scene(self.layout, params, self.font, score=self.score)  # raises ValueError / RuntimeError

    def _compose(self, now, media_frame=None):
        """The frame to show: temporary scene > media video > idle scene (media audio keeps playing), with
        the clamp indicator on top"""
        frame = media_frame
        ov = self.overlay
        if ov is not None:
            if ov.finished(now):
                self._end_overlay(ov, "done")
            else:
                frame = ov.frame(now)
        if frame is None:
            frame = self.scene.frame(now)
        return self._clamp_corner(frame)

    def clamp_color(self):
        """Indicator color of the clamp state (bytes r g b), None = nothing to show"""
        r = self.debug.robot_snapshot()
        c = r.get("clamp") if r else None
        if c is None or time.time() - r["time"] > 1.5:  # no fresh data: MCU off / not sending
            return None
        state = c["state"]
        return self.clamp_colors["moving" if state in ("opening", "closing") else state] \
            if state in ("open", "closed", "opening", "closing", "offline") else None

    def _clamp_corner(self, frame):
        """Clamp state as a square in the top-left corner: green open, yellow moving, red closed.
        Not while media plays (music / video uses the whole display)."""
        if not self.clamp_indicator or self.player is not None:
            return frame
        rgb = self.clamp_color()
        if rgb is None:
            return frame
        fw = self.layout.frame_w
        n = min(self.clamp_size, fw, self.layout.frame_h)
        buf = bytearray(frame)
        for y in range(n):
            i = y * fw * 3
            buf[i:i + n * 3] = rgb * n
        return bytes(buf)

    def set_clamp_indicator(self, enabled):
        self.clamp_indicator = bool(enabled)
        self.state.set("clamp_indicator", self.clamp_indicator)
        return self.clamp_indicator

    # =================================================================================================
    # media
    # =================================================================================================
    def _next_media(self):
        p = self.player
        if p is None:
            return None, None, 1.0
        try:
            item = p.next(timeout=0.005)
        except Exception as e:  # noqa: BLE001 - a broken player must not stop the stream
            log.warning("media: %s", e)
            item = None
        if item is None:
            self._finish_media(p, "end")
            return None, None, 1.0
        frame, audio = item
        info = self.player_info or {}
        return frame, audio, info.get("volume", 1.0)

    def media_path(self, source):
        if "://" in source or source.startswith(("video=", "audio=")) or os.path.isabs(source):
            return source
        for path in (os.path.join(resolve(self.cfg["media"]["dir"]), source), resolve(source)):
            if os.path.isfile(path):
                return path
        raise ValueError(f"no such media file: {source} (media dir: {resolve(self.cfg['media']['dir'])})")

    def play_media(self, source, loop=False, volume=1.0, video=True, audio=True):
        if not self.ffmpeg:
            raise RuntimeError("ffmpeg is not installed")
        req = {"source": source, "path": self.media_path(source), "loop": bool(loop), "volume": float(volume),
               "video": bool(video), "audio": bool(audio)}
        with self.media_lock:
            self.media_request = req
        if self.session is not None:
            self._start_requested_media()
            return {"state": "starting", **req}
        return {"state": "queued (waiting for the MCU stream)", **req}

    def _start_requested_media(self):
        s = self.session
        with self.media_lock:
            req = self.media_request
            if req is None or s is None:
                return
            self.media_request = None
        threading.Thread(target=self._create_player, args=(req, s), name="media-start", daemon=True).start()

    def _create_player(self, req, s):
        try:
            p = MediaPlayer(req["path"], self.cfg["media"], self.layout.frame_w, self.layout.frame_h, s.rate_hz,
                            s.n, s.fps, loop=req["loop"], want_video=req["video"], want_audio=req["audio"])
        except Exception as e:  # noqa: BLE001 - report anything (ffmpeg errors, bad files)
            log.warning("media %s: %s", req["source"], e)
            self.debug.add_event("media_error", source=req["source"], error=str(e))
            return
        info = {**req, "has_video": p.has_video, "has_audio": p.has_audio, "duration_s": p.duration,
                "live": p.live, "n": s.n, "rate_hz": s.rate_hz, "started": time.time()}
        with self.media_lock:
            old, self.player, self.player_info = self.player, p, info
        if old is not None:
            old.close()
        log.info("media: playing %s", req["source"])
        self.debug.add_event("media_start", source=req["source"])

    def _check_player(self, s):
        p = self.player
        if p is not None and (p.n != s.n or p.fs != s.rate_hz):
            self._finish_media(p, "stream parameters changed")

    def _finish_media(self, p, why):
        with self.media_lock:
            if self.player is p:
                self.player, self.player_info = None, None
        p.close()
        log.info("media: %s", why)
        self.debug.add_event("media_end", reason=why)

    def stop_media(self):
        with self.media_lock:
            p, self.player, self.player_info, self.media_request = self.player, None, None, None
        if p is not None:
            p.close()
            self.debug.add_event("media_end", reason="stopped")

    def media_status(self):
        with self.media_lock:
            info, p, req = self.player_info, self.player, self.media_request
        out = {"playing": None, "queued": req}
        if info is not None and p is not None:
            out["playing"] = {**info, "position_s": round(p.position_s(), 2), "dropped": p.dropped}
        return out

    def list_media(self):
        d = resolve(self.cfg["media"]["dir"])
        try:
            names = sorted(f for f in os.listdir(d) if os.path.isfile(os.path.join(d, f)))
        except FileNotFoundError:
            names = []
        return {"dir": d, "files": names}

    # =================================================================================================
    # settings (API)
    # =================================================================================================
    def set_scene(self, params):
        """Idle content, or with duration_s (text: also loops) a temporary scene over everything"""
        if params.get("type") == "text":  # same rules as POST /api/text
            self.show_text({k: v for k, v in params.items() if k != "type"})
            return self.scene.describe()
        scene = self._make_scene(params)
        if scene.temporary:
            self.overlay = scene
            self.debug.add_event("overlay", **scene.info())
            return scene.describe()
        self.scene = scene
        self.state.set("scene", scene.describe())
        return scene.describe()

    def set_brightness(self, value):
        self.encoder.set_brightness(value)
        self.state.set("brightness", self.encoder.brightness)
        return self.encoder.brightness

    # ---- text (rendered here, streamed as frames) ----
    def show_text(self, params):
        """Persistent text (idle content) or, with duration_s / loops, a temporary message over everything"""
        from .text import TextScene
        scene = TextScene(self.layout, params, self.font)  # raises ValueError / RuntimeError
        if scene.temporary:
            self.overlay = scene
        else:
            self.overlay = None
            self.scene = scene
            self.state.set("scene", scene.describe())
        self.debug.add_event("text", text=scene.text, **scene.info())
        return {"text": scene.text, **scene.info()}

    def clear_text(self):
        """Remove the temporary message (text or score); persistent text goes back to 'off'"""
        ov, self.overlay = self.overlay, None
        if ov is not None:
            self.debug.add_event("overlay_end", type=ov.kind, reason="cleared")
        if self.scene.kind == "text":
            self.scene = Scene(self.layout)
            self.state.set("scene", {"type": "off"})
        return self.text_status()

    def _end_overlay(self, ov, why):
        if self.overlay is ov:
            self.overlay = None
            self.debug.add_event("overlay_end", type=ov.kind, reason=why)

    def text_status(self):
        ov = self.overlay
        return {"temporary": None if ov is None else {**ov.describe(), **ov.info()},
                "scene": self.scene.describe()}

    def preview_png(self, scale=8):
        """What the display shows (before gamma / brightness), scaled up, as PNG"""
        from io import BytesIO

        from PIL import Image
        rgb = self.last_rgb if self.streaming else None
        if rgb is None:  # not streaming: render the current content on demand
            rgb = self._compose(time.monotonic())
        w, h = self.layout.frame_w, self.layout.frame_h
        scale = max(1, min(32, int(scale)))
        img = Image.frombytes("RGB", (w, h), bytes(rgb)).resize((w * scale, h * scale), Image.Resampling.NEAREST)
        buf = BytesIO()
        img.save(buf, "PNG")
        return buf.getvalue()

    def set_strip(self, data):
        self.strip.update(data)  # raises ValueError
        self.strip_custom = True
        with self.cv:
            self.strip_sent_at = time.monotonic()
            self.cmd_q.extend(self.strip.commands())
            self.cv.notify_all()
        saved = self.strip.to_dict()
        saved.pop("modes", None)
        saved.pop("led_count", None)
        self.state.set("strip", saved)
        return self.strip_status()

    def strip_status(self):
        m = self.mcu
        return {**self.strip.to_dict(), "crc": self.strip.crc(),
                "mcu_crc": m["strip_crc"] if m else None,
                "in_sync": bool(m) and m["strip_crc"] == self.strip.crc()}

    def set_audio(self, volume=None, muted=None):
        if volume is not None:
            self.mixer.volume = max(0.0, min(2.0, float(volume)))
            self.state.set("volume", self.mixer.volume)
        if muted is not None:
            self.mixer.muted = bool(muted)
            self.state.set("muted", self.mixer.muted)
        return self.audio_status()

    def audio_status(self):
        return {"volume": self.mixer.volume, "muted": self.mixer.muted, "playing": self.mixer.playing(),
                "peak": round(self.mixer.peak, 3), "duty_center": self.mixer.duty_center}

    def play_sound(self, source=None, volume=1.0, name="sound"):
        """A clip mixed over everything else. source None / 'startup' / 'chime' = built-in sounds."""
        rate = round((self.session.rate_hz if self.session else None) or (self.mcu or {}).get("rate_hz") or 36000)
        if source in (None, "", "startup"):
            samples = self._startup_samples(rate)
        elif source == "chime":
            samples = chime(rate)
        else:
            if not self.ffmpeg:
                raise RuntimeError("ffmpeg is not installed")
            samples = load_clip(self.media_path(source), rate, self.ffmpeg)
        self.mixer.play(Clip(samples, volume, name, expires=time.monotonic() + 5.0))
        return {"playing": name, "seconds": round(len(samples) / rate, 2)}

    def set_debug(self, period_ms=None, send_desc=False):
        if period_ms is not None:
            self.debug_period = max(0, min(60000, int(period_ms)))
        with self.cv:
            self.cmd_q.append(P.debug_config(self.debug_period, send_desc))
            self.cv.notify_all()
        return {"period_ms": self.debug_period}

    def send_command(self, frame):
        """Raw command frame to the MCU (future features)"""
        with self.cv:
            self.cmd_q.append(frame)
            self.cv.notify_all()

    # =================================================================================================
    # status
    # =================================================================================================
    def status(self):
        now = time.monotonic()
        m = self.mcu
        mcu = None
        if m is not None:
            mcu = {k: m[k] for k in ("boot_id", "uptime_ms", "reset_causes", "power_name", "vin_mv", "state_name",
                                     "rx_errors", "audio_underruns", "led_underruns", "cmd_count", "power_events",
                                     "vars_count", "logs_dropped", "matrix_leds", "strip_leds", "rate_hz",
                                     "max_packet", "proto")}
            mcu["cpu_percent"] = m["cpu_permille"] / 10.0
            mcu["seen_s_ago"] = round(now - self.mcu_seen, 2)
            mcu["online"] = now - self.mcu_seen < 1.5
        s = self.session
        return {
            "link": {"connected": self.link.connected, "port": self.link.port_in_use, "rx_bytes": self.link.rx_bytes,
                     "tx_bytes": self.link.tx_bytes, "bad_frames": self.link.parser.bad},
            "mcu": mcu,
            "boots_seen": self.boots,
            "stream": {"active": self.streaming, **(s.describe() if s else {}), "mcu_underruns": self.mcu_underruns,
                       "mcu_matrix_skips": self.mcu_matrix_skips, **self.stats},
            "media": self.media_status(),
            "matrix": {"width": self.layout.width, "height": self.layout.height,
                       "brightness": self.encoder.brightness, "max_brightness": self.encoder.max_brightness,
                       "current_a": round(self.matrix_current_a, 2), "scene": self.scene.describe(),
                       "overlay": None if self.overlay is None else self.overlay.info(),
                       "clamp_indicator": self.clamp_indicator},
            "audio": self.audio_status(),
            "strip": self.strip_status(),
            "camera": self.camera.status(),
            "mic": self.mic.status(),
        }
