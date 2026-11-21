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
    for kind, data in c.events():      # live: status / vars / robot / log / event / tasks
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

    # ---- live ----
    def events(self):
        """Generator of (kind, data) from the server-sent event stream (blocks; run it in a thread)"""
        req = urllib.request.Request(self.base + "/api/events")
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
