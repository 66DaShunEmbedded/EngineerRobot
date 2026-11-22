"""
Small client for the erlink HTTP API, for the website backend (stdlib only).

    from erlink.client import Client
    c = Client("http://127.0.0.1:8765")
    c.status()["mcu"]["vin_mv"]
    c.robot()["clamp"]["state"], c.robot()["arm"]["pitch_deg"]
    c.set_strip({"segments": [{"mode": "breathe", "color": "#ff0000", "speed": 64}]})
    c.show_text("ENGINEER", color="#00ffff")                  # stays (idle content)
    c.show_text("ORE +1", color="rainbow", duration_s=3)      # temporary, then back to what was shown
    c.play("intro.mp4")
    c.score_event("red", "exchange", ore="silver", level=3, bonus="upgrade")   # score calculator
    c.score()["teams"]["red"]["total"]
    open("cam.jpg", "wb").write(c.camera_snapshot())
    for kind, data in c.events():      # live: status / vars / robot / log / event / tasks / score
        ...
"""

import json
import urllib.error
import urllib.request


class ApiError(RuntimeError):
    pass


class Client:
    def __init__(self, base="http://127.0.0.1:8765", timeout=5.0):
        self.base = base.rstrip("/")
        self.timeout = timeout

    def _call(self, method, path, body=None):
        data = None if body is None else json.dumps(body).encode("utf-8")
        req = urllib.request.Request(self.base + path, data=data, method=method,
                                     headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as r:
                return json.loads(r.read().decode("utf-8"))
        except urllib.error.HTTPError as e:
            try:
                msg = json.loads(e.read().decode("utf-8")).get("error", str(e))
            except ValueError:
                msg = str(e)
            raise ApiError(msg) from e

    # ---- status / debug ----
    def status(self):
        return self._call("GET", "/api/status")

    def robot(self):
        """clamp state / arm pitch + roll in degrees / remote / wheels"""
        return self._call("GET", "/api/robot")

    def vars(self):
        return self._call("GET", "/api/debug/vars")

    def logs(self, since=0, limit=200):
        return self._call("GET", f"/api/debug/logs?since={since}&limit={limit}")["logs"]

    def events_log(self, since=0):
        return self._call("GET", f"/api/debug/events?since={since}")["events"]

    def tasks(self):
        return self._call("GET", "/api/debug/tasks")

    def set_debug_period(self, period_ms):
        return self._call("POST", "/api/debug/config", {"period_ms": period_ms})

    # ---- outputs ----
    def strip(self):
        return self._call("GET", "/api/strip")

    def set_strip(self, cfg):
        return self._call("PUT", "/api/strip", cfg)

    def set_scene(self, scene):
        return self._call("PUT", "/api/matrix", {"scene": scene})

    def show_text(self, text, **opts):
        """Text on the display (rendered on the Pi). opts: mode, color ('rainbow'), background, speed,
        direction, size, font, bold, smooth, align, gap, blink_hz, hold_s, duration_s / loops (temporary)"""
        return self._call("POST", "/api/text", {"text": text, **opts})

    def clear_text(self):
        return self._call("DELETE", "/api/text")

    def text(self):
        return self._call("GET", "/api/text")

    def fonts(self):
        return self._call("GET", "/api/text/fonts")

    def preview_png(self, scale=8):
        """PNG bytes of what the display shows"""
        with urllib.request.urlopen(f"{self.base}/api/matrix/preview.png?scale={scale}", timeout=self.timeout) as r:
            return r.read()

    def set_brightness(self, value):
        return self._call("PUT", "/api/matrix", {"brightness": value})

    def play(self, source, loop=False, volume=1.0, video=True, audio=True):
        return self._call("POST", "/api/media/play",
                          {"source": source, "loop": loop, "volume": volume, "video": video, "audio": audio})

    def stop(self):
        return self._call("POST", "/api/media/stop")

    def media(self):
        return self._call("GET", "/api/media")

    def set_audio(self, volume=None, muted=None):
        return self._call("PUT", "/api/audio", {"volume": volume, "muted": muted})

    def sound(self, source="startup", volume=1.0):
        return self._call("POST", "/api/sound", {"source": source, "volume": volume})

    def set_clamp_indicator(self, enabled):
        """Clamp state square in the top-left corner of the display"""
        return self._call("PUT", "/api/matrix", {"clamp_indicator": bool(enabled)})

    def show_score(self, seconds=None):
        """Score on the display: for `seconds` (temporary), or as the idle content"""
        scene = {"type": "score", **({"duration_s": seconds} if seconds else {})}
        return self.set_scene(scene)

    # ---- camera ----
    def camera(self):
        return self._call("GET", "/api/camera")

    def camera_devices(self):
        """USB cameras on the Pi: path, name, formats with sizes and frame rates; which one 'auto' takes"""
        return self._call("GET", "/api/camera/devices")

    def set_camera(self, **settings):
        """enabled, device, width, height, fps, format, quality, rotate, flip"""
        return self._call("PUT", "/api/camera", settings)

    def camera_snapshot(self):
        """JPEG bytes of the current camera picture"""
        with urllib.request.urlopen(f"{self.base}/api/camera/snapshot.jpg", timeout=self.timeout) as r:
            return r.read()

    # ---- microphone ----
    def mic(self):
        return self._call("GET", "/api/mic")

    def mic_devices(self):
        """Microphones on the Pi (ALSA capture devices); which one 'auto' takes, which belongs to the camera"""
        return self._call("GET", "/api/mic/devices")

    def set_mic(self, **settings):
        """enabled, device ('auto', 'plughw:CARD=BRIO,DEV=0', 'test'), rate (8000 / 16000 / 24000 / 32000 / 48000)"""
        return self._call("PUT", "/api/mic", settings)

    # ---- match score ----
    def score(self):
        return self._call("GET", "/api/score")

    def score_rules(self):
        return self._call("GET", "/api/score/rules")

    def score_event(self, team, kind, **fields):
        """kind: exchange (ore, level, bonus) / vision (task) / ar_task (level) / zone (open) / ball /
        penalty (type, seconds) / adjust (points, note) / gold_lost (team None)"""
        return self._call("POST", "/api/score/event", {"team": team, "kind": kind, **fields})

    def score_undo(self, event_id=None, team=None):
        return self._call("POST", "/api/score/undo", {"id": event_id, "team": team})

    def score_setup(self, red=None, blue=None, us=None, label=None):
        body = {"teams": {k: v for k, v in (("red", red), ("blue", blue)) if v is not None}}
        if us is not None:
            body["us"] = us or None
        if label is not None:
            body["label"] = label
        return self._call("PUT", "/api/score/setup", body)

    def score_clock(self, action, value=None):
        """start / pause / toggle / reset / set (value = elapsed s) / nudge (value = +-s)"""
        return self._call("POST", "/api/score/clock", {"action": action, "value": value})

    def end_round(self, winner=None):
        return self._call("POST", "/api/score/round", {"action": "end", "winner": winner})

    def new_match(self):
        return self._call("POST", "/api/score/round", {"action": "new_match"})

    # ---- live ----
    def events(self, topics=None):
        """Generator of (kind, data) from the server-sent event stream (blocks; run it in a thread).
        topics: e.g. ["robot", "score"] to receive only those"""
        query = "?topics=" + ",".join(topics) if topics else ""
        req = urllib.request.Request(self.base + "/api/events" + query)
        with urllib.request.urlopen(req, timeout=None) as r:
            kind, data = None, []
            for raw in r:
                line = raw.decode("utf-8").rstrip("\r\n")
                if line.startswith("event:"):
                    kind = line[6:].strip()
                elif line.startswith("data:"):
                    data.append(line[5:].strip())
                elif not line and kind:
                    yield kind, json.loads("\n".join(data))
                    kind, data = None, []
