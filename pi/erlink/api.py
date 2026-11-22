"""
HTTP JSON API and the dashboard (stdlib only). See pi/README.md for the full list.

  GET  /  /operator  /monitor            dashboard pages (erlink/web/)
  GET  /api/status                      everything at a glance (link, MCU, stream, media, matrix, audio, strip, camera)
  GET  /api/robot                       clamp state, arm pitch / roll (deg), remote, wheels (robot.py)
  GET  /api/events?topics=a,b           server-sent events: status (1 s), vars, robot, log, event, tasks, score
  GET  /api/debug/vars | logs?since=N | events?since=N | tasks
  POST /api/debug/config                {"period_ms": 100, "send_desc": false}
  GET  /api/strip       PUT /api/strip  {"enabled", "brightness", "segments": [...]}
  GET  /api/matrix      PUT /api/matrix {"brightness": 0.05, "scene": {...}, "clamp_indicator": true}
  GET  /api/matrix/preview.png?scale=8  what the display shows
  POST /api/text        {"text": "工程", "color": "rainbow", "mode": "auto", "duration_s": 5, ...} (text.py)
  GET  /api/text        DELETE /api/text     GET /api/text/fonts
  GET  /api/media       POST /api/media/play {"source": "x.mp4", "loop": false, "volume": 1.0}
                        POST /api/media/stop
  GET  /api/audio       PUT /api/audio  {"volume": 1.0, "muted": false}
  POST /api/sound                       {"source": "startup" | "chime" | "file.wav", "volume": 1.0}
  GET  /api/camera      PUT /api/camera {"device": "auto", "width": 640, "height": 480, "fps": 30, ...} (camera.py)
  GET  /api/camera/devices              USB cameras with their formats, sizes, frame rates
  GET  /api/camera/stream.mjpg?fps=15   live picture (multipart JPEG, for <img>)   GET /api/camera/snapshot.jpg
  GET  /api/mic         PUT /api/mic    {"device": "auto", "rate": 16000, "enabled": true} (mic.py)
  GET  /api/mic/devices                 microphones (ALSA capture devices), which one is the camera's
  GET  /api/mic/stream.pcm              live sound: raw 16-bit mono PCM, rate in the X-Audio-Rate header
  GET  /api/score       GET /api/score/rules                                       (score.py)
  POST /api/score/event {"team": "red", "kind": "exchange", "ore": "silver", "level": 2, "bonus": "upgrade"}
  POST /api/score/undo  {"id": 12} | {"team": "blue"} | {}
  PUT  /api/score/setup {"teams": {"red": "Team A", "blue": "Team B"}, "us": "red", "label": "Group, match 3"}
  POST /api/score/clock {"action": "start" | "pause" | "toggle" | "reset" | "set" | "nudge", "value": s}
  POST /api/score/round {"action": "end", "winner": optional} | {"action": "new_match"}
"""

import json
import logging
import os
import queue
import socket
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

log = logging.getLogger("erlink.api")

WEB_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "web")
PAGES = {"/": "index.html", "/operator": "operator.html", "/monitor": "monitor.html"}
CONTENT_TYPES = {".html": "text/html; charset=utf-8", ".css": "text/css; charset=utf-8",
                 ".js": "text/javascript; charset=utf-8", ".svg": "image/svg+xml", ".png": "image/png",
                 ".ico": "image/x-icon", ".json": "application/json", ".webmanifest": "application/manifest+json"}


class ApiError(Exception):
    def __init__(self, status, message):
        super().__init__(message)
        self.status = status


def _body_dict(body):
    if not isinstance(body, dict):
        raise ApiError(HTTPStatus.BAD_REQUEST, "JSON object expected")
    return body


class Handler(BaseHTTPRequestHandler):
    server_version = "erlink"
    protocol_version = "HTTP/1.1"
    engine = None
    cors = True

    # ---- plumbing ----
    def log_message(self, fmt, *args):
        log.debug("%s %s", self.address_string(), fmt % args)

    def _headers(self, status, ctype, length=None, extra=()):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        if length is not None:
            self.send_header("Content-Length", str(length))
        if self.cors:
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS")
            self.send_header("Access-Control-Allow-Headers", "Content-Type")
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()

    def _json(self, obj, status=HTTPStatus.OK):
        data = json.dumps(obj, ensure_ascii=False, default=str).encode("utf-8")
        self._headers(status, "application/json; charset=utf-8", len(data))
        self.wfile.write(data)

    def _read_json(self):
        n = int(self.headers.get("Content-Length") or 0)
        if n == 0:
            return {}
        try:
            return json.loads(self.rfile.read(n).decode("utf-8"))
        except (ValueError, UnicodeDecodeError) as e:
            raise ApiError(HTTPStatus.BAD_REQUEST, f"bad JSON: {e}") from e

    def do_OPTIONS(self):  # noqa: N802 - http.server naming
        self._headers(HTTPStatus.NO_CONTENT, "text/plain", 0)

    def do_GET(self):  # noqa: N802
        self._dispatch("GET")

    def do_POST(self):  # noqa: N802
        self._dispatch("POST")

    def do_PUT(self):  # noqa: N802
        self._dispatch("PUT")

    def do_DELETE(self):  # noqa: N802
        self._dispatch("DELETE")

    def _dispatch(self, method):
        url = urlparse(self.path)
        query = {k: v[-1] for k, v in parse_qs(url.query).items()}
        path = url.path.rstrip("/") or "/"
        route = ROUTES.get((method, path))
        try:
            if route is None:
                if method == "GET" and not path.startswith("/api"):
                    self._static(path)
                    return
                raise ApiError(HTTPStatus.NOT_FOUND, f"no route {method} {url.path}")
            body = self._read_json() if method in ("POST", "PUT") else None
            result = route(self, query, body)
            if result is not None:
                self._json(result)
        except ApiError as e:
            self._json({"error": str(e)}, e.status)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            self.close_connection = True
        except (ValueError, RuntimeError, OSError) as e:
            self._json({"error": str(e)}, HTTPStatus.BAD_REQUEST)
        except Exception as e:  # noqa: BLE001 - report, keep serving
            log.exception("API %s %s", method, url.path)
            self._json({"error": f"internal error: {e}"}, HTTPStatus.INTERNAL_SERVER_ERROR)

    def _static(self, path):
        """Dashboard files: flat erlink/web/ folder, no sub folders"""
        name = PAGES.get(path) or path.lstrip("/")
        ext = os.path.splitext(name)[1].lower()
        full = os.path.join(WEB_DIR, name)
        if any(c in name for c in "/\\:") or name.startswith(".") or ext not in CONTENT_TYPES or not os.path.isfile(full):
            raise ApiError(HTTPStatus.NOT_FOUND, f"no page {path}")
        with open(full, "rb") as f:
            data = f.read()
        self._headers(HTTPStatus.OK, CONTENT_TYPES[ext], len(data), extra=(("Cache-Control", "no-cache"),))
        self.wfile.write(data)

    # ---- routes ----
    def routes(self, q, body):
        return {"routes": sorted(f"{m} {p}" for m, p in ROUTES)}

    def status(self, q, body):
        return self.engine.status()

    def robot(self, q, body):
        r = self.engine.debug.robot_snapshot()
        if r is None:
            raise ApiError(HTTPStatus.SERVICE_UNAVAILABLE, "no robot data yet (MCU offline or still starting)")
        return {**r, "age_s": round(time.time() - r["time"], 2)}

    def debug_vars(self, q, body):
        return self.engine.debug.vars_snapshot()

    def debug_logs(self, q, body):
        return {"logs": self.engine.debug.logs_since(int(q.get("since", 0)), int(q.get("limit", 200)))}

    def debug_events(self, q, body):
        return {"events": self.engine.debug.events_since(int(q.get("since", 0)), int(q.get("limit", 200)))}

    def debug_tasks(self, q, body):
        return self.engine.debug.tasks or {"tasks": []}

    def debug_config(self, q, body):
        body = _body_dict(body)
        return self.engine.set_debug(body.get("period_ms"), bool(body.get("send_desc", False)))

    def get_strip(self, q, body):
        return self.engine.strip_status()

    def put_strip(self, q, body):
        return self.engine.set_strip(_body_dict(body))

    def get_matrix(self, q, body):
        return self.engine.status()["matrix"]

    def put_matrix(self, q, body):
        body = _body_dict(body)
        if "brightness" in body:
            self.engine.set_brightness(float(body["brightness"]))
        if "clamp_indicator" in body:
            self.engine.set_clamp_indicator(body["clamp_indicator"])
        if "scene" in body:
            self.engine.set_scene(_body_dict(body["scene"]))
        return self.engine.status()["matrix"]

    def matrix_preview(self, q, body):
        data = self.engine.preview_png(int(q.get("scale", 8)))
        self._headers(HTTPStatus.OK, "image/png", len(data), extra=(("Cache-Control", "no-store"),))
        self.wfile.write(data)

    def show_text(self, q, body):
        body = _body_dict(body)
        if "text" not in body:
            raise ApiError(HTTPStatus.BAD_REQUEST, "text missing")
        return self.engine.show_text(body)

    def get_text(self, q, body):
        return self.engine.text_status()

    def clear_text(self, q, body):
        return self.engine.clear_text()

    def text_fonts(self, q, body):
        from .text import font_chain, fonts
        chain = font_chain(None, self.engine.font)
        return {"default_chain": [os.path.splitext(os.path.basename(p))[0] for p in chain if p],
                "fonts": sorted(fonts())}

    def get_media(self, q, body):
        return {**self.engine.media_status(), **self.engine.list_media()}

    def media_play(self, q, body):
        body = _body_dict(body)
        if not body.get("source"):
            raise ApiError(HTTPStatus.BAD_REQUEST, "source missing")
        return self.engine.play_media(str(body["source"]), body.get("loop", False), body.get("volume", 1.0),
                                      body.get("video", True), body.get("audio", True))

    def media_stop(self, q, body):
        self.engine.stop_media()
        return self.engine.media_status()

    def get_audio(self, q, body):
        return self.engine.audio_status()

    def put_audio(self, q, body):
        body = _body_dict(body)
        return self.engine.set_audio(body.get("volume"), body.get("muted"))

    def sound(self, q, body):
        body = _body_dict(body)
        return self.engine.play_sound(body.get("source"), float(body.get("volume", 1.0)),
                                      str(body.get("name", "sound")))

    # ---- camera ----
    def get_camera(self, q, body):
        return self.engine.camera.status()

    def put_camera(self, q, body):
        return self.engine.camera.configure(_body_dict(body))

    def camera_devices(self, q, body):
        return self.engine.camera.devices()

    def camera_snapshot(self, q, body):
        try:
            data = self.engine.camera.snapshot()
        except RuntimeError as e:
            raise ApiError(HTTPStatus.SERVICE_UNAVAILABLE, str(e)) from e
        self._headers(HTTPStatus.OK, "image/jpeg", len(data), extra=(("Cache-Control", "no-store"),))
        self.wfile.write(data)

    def camera_stream(self, q, body):
        """multipart/x-mixed-replace JPEG stream; always the newest frame, ?fps=N caps the rate"""
        cam = self.engine.camera
        if not cam.acquire():
            raise ApiError(HTTPStatus.SERVICE_UNAVAILABLE, "too many camera viewers")
        try:
            min_dt = 1.0 / float(q["fps"]) if float(q.get("fps") or 0) > 0 else 0.0
        except ValueError:
            min_dt = 0.0
        try:
            try:  # small send buffer: a slow client skips frames instead of queueing seconds of video
                self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 96 * 1024)
                self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            except OSError:
                pass
            self._headers(HTTPStatus.OK, "multipart/x-mixed-replace; boundary=frame",
                          extra=(("Cache-Control", "no-store"), ("Connection", "close"), ("X-Accel-Buffering", "no")))
            seq, last = 0, 0.0
            while not cam.closed:
                got = cam.wait_frame(seq, timeout=1.5)
                if got is None:  # no picture: say why (and notice viewers that left)
                    jpeg = cam.placeholder()
                    if jpeg is None:
                        continue
                else:
                    seq, jpeg = got
                    now = time.monotonic()
                    if min_dt and now - last < min_dt:
                        continue
                    last = now
                self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n" % len(jpeg)
                                 + jpeg + b"\r\n")
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, OSError):
            pass
        finally:
            cam.release()
            self.close_connection = True
        return None

    # ---- microphone ----
    def get_mic(self, q, body):
        return self.engine.mic.status()

    def put_mic(self, q, body):
        return self.engine.mic.configure(_body_dict(body))

    def mic_devices(self, q, body):
        return self.engine.mic.devices()

    def mic_stream(self, q, body):
        """Raw 16-bit mono PCM (rate in X-Audio-Rate) until the settings change; silence keeps it alive"""
        mic = self.engine.mic
        lis = mic.subscribe()
        if lis is None:
            raise ApiError(HTTPStatus.SERVICE_UNAVAILABLE, "too many listeners")
        try:
            try:  # small send buffer: a slow client drops sound instead of queueing seconds of it
                self.connection.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 16 * 1024)
                self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            except OSError:
                pass
            self._headers(HTTPStatus.OK, f"audio/L16; rate={lis.rate}; channels=1",
                          extra=(("Cache-Control", "no-store"), ("Connection", "close"), ("X-Audio-Rate", str(lis.rate)),
                                 ("Access-Control-Expose-Headers", "X-Audio-Rate")))
            silence = bytes(int(lis.rate * 0.1) * 2)
            while True:
                data = mic.read(lis, timeout=1.0)
                if data is None:
                    break
                self.wfile.write(data or silence)  # nothing for 1 s (mic down): a little silence checks the client
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, OSError):
            pass
        finally:
            mic.unsubscribe(lis)
            self.close_connection = True
        return None

    # ---- score ----
    def get_score(self, q, body):
        return self.engine.score.snapshot()

    def score_rules(self, q, body):
        from .score import RULES
        return RULES

    def score_event(self, q, body):
        return self.engine.score.add(_body_dict(body))

    def score_undo(self, q, body):
        body = _body_dict(body)
        return self.engine.score.remove(body.get("id"), body.get("team"))

    def score_setup(self, q, body):
        return self.engine.score.setup(_body_dict(body))

    def score_clock(self, q, body):
        body = _body_dict(body)
        return self.engine.score.clock(str(body.get("action", "")), body.get("value"))

    def score_round(self, q, body):
        body = _body_dict(body)
        action = body.get("action")
        if action == "end":
            return self.engine.score.end_round(body.get("winner"))
        if action == "new_match":
            return self.engine.score.new_match()
        raise ApiError(HTTPStatus.BAD_REQUEST, "action must be end or new_match")

    # ---- live ----
    def events(self, q, body):
        """Server-sent events: 'status' every second, plus 'vars', 'robot', 'log', 'event', 'tasks', 'score' as
        they come. ?topics=status,robot,score limits the stream (less traffic for small clients)."""
        topics = {t for t in q.get("topics", "").split(",") if t} or None
        self._headers(HTTPStatus.OK, "text/event-stream", extra=(("Cache-Control", "no-cache"),
                                                                  ("Connection", "keep-alive")))
        sub = self.engine.debug.subscribe()
        try:
            if topics is None or "status" in topics:
                self._sse("status", self.engine.status())
            if topics is None or "score" in topics:
                self._sse("score", self.engine.score.snapshot())
            next_status = time.monotonic() + 1.0
            while True:
                timeout = max(0.05, next_status - time.monotonic())
                try:
                    kind, data = sub.get(timeout=timeout)
                    if topics is None or kind in topics:
                        self._sse(kind, data)
                except queue.Empty:
                    pass
                if time.monotonic() >= next_status:
                    next_status = time.monotonic() + 1.0
                    if topics is None or "status" in topics:
                        self._sse("status", self.engine.status())
                    else:
                        self.wfile.write(b": keep-alive\n\n")
                        self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, OSError):
            pass
        finally:
            self.engine.debug.unsubscribe(sub)
            self.close_connection = True
        return None

    def _sse(self, kind, data):
        payload = json.dumps(data, ensure_ascii=False, default=str)
        self.wfile.write(f"event: {kind}\ndata: {payload}\n\n".encode("utf-8"))
        self.wfile.flush()


ROUTES = {
    ("GET", "/api"): Handler.routes,
    ("GET", "/api/status"): Handler.status,
    ("GET", "/api/events"): Handler.events,
    ("GET", "/api/robot"): Handler.robot,
    ("GET", "/api/debug/vars"): Handler.debug_vars,
    ("GET", "/api/debug/logs"): Handler.debug_logs,
    ("GET", "/api/debug/events"): Handler.debug_events,
    ("GET", "/api/debug/tasks"): Handler.debug_tasks,
    ("POST", "/api/debug/config"): Handler.debug_config,
    ("GET", "/api/strip"): Handler.get_strip,
    ("PUT", "/api/strip"): Handler.put_strip,
    ("GET", "/api/matrix"): Handler.get_matrix,
    ("PUT", "/api/matrix"): Handler.put_matrix,
    ("GET", "/api/matrix/preview.png"): Handler.matrix_preview,
    ("POST", "/api/text"): Handler.show_text,
    ("GET", "/api/text"): Handler.get_text,
    ("DELETE", "/api/text"): Handler.clear_text,
    ("GET", "/api/text/fonts"): Handler.text_fonts,
    ("GET", "/api/media"): Handler.get_media,
    ("POST", "/api/media/play"): Handler.media_play,
    ("POST", "/api/media/stop"): Handler.media_stop,
    ("GET", "/api/audio"): Handler.get_audio,
    ("PUT", "/api/audio"): Handler.put_audio,
    ("POST", "/api/sound"): Handler.sound,
    ("GET", "/api/camera"): Handler.get_camera,
    ("PUT", "/api/camera"): Handler.put_camera,
    ("GET", "/api/camera/devices"): Handler.camera_devices,
    ("GET", "/api/camera/stream.mjpg"): Handler.camera_stream,
    ("GET", "/api/camera/snapshot.jpg"): Handler.camera_snapshot,
    ("GET", "/api/mic"): Handler.get_mic,
    ("PUT", "/api/mic"): Handler.put_mic,
    ("GET", "/api/mic/devices"): Handler.mic_devices,
    ("GET", "/api/mic/stream.pcm"): Handler.mic_stream,
    ("GET", "/api/score"): Handler.get_score,
    ("GET", "/api/score/rules"): Handler.score_rules,
    ("POST", "/api/score/event"): Handler.score_event,
    ("POST", "/api/score/undo"): Handler.score_undo,
    ("PUT", "/api/score/setup"): Handler.score_setup,
    ("POST", "/api/score/clock"): Handler.score_clock,
    ("POST", "/api/score/round"): Handler.score_round,
}


class ApiServer:
    def __init__(self, engine, host, port, cors=True):
        handler = type("BoundHandler", (Handler,), {"engine": engine, "cors": cors})
        self.httpd = ThreadingHTTPServer((host, port), handler)
        self.httpd.daemon_threads = True
        self.thread = threading.Thread(target=self.httpd.serve_forever, name="api", daemon=True)

    def start(self):
        self.thread.start()
        host, port = self.httpd.server_address[:2]
        log.info("dashboard on http://%s:%d/ (API: /api)", host, port)

    def stop(self):
        self.httpd.shutdown()
        self.httpd.server_close()
