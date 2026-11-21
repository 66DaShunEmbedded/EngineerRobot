"""
HTTP JSON API for the control website (stdlib only). See pi/README.md for the full list.

  GET  /api/status                      everything at a glance (link, MCU, stream, media, matrix, audio, strip)
  GET  /api/robot                       clamp state, arm pitch / roll (deg), remote, wheels (robot.py)
  GET  /api/events                      server-sent events: status (1 s), vars, robot, log, event, tasks
  GET  /api/debug/vars | logs?since=N | events?since=N | tasks
  POST /api/debug/config                {"period_ms": 100, "send_desc": false}
  GET  /api/strip       PUT /api/strip  {"enabled", "brightness", "segments": [...]}
  GET  /api/matrix      PUT /api/matrix {"brightness": 0.05, "scene": {"type": "image", "path": "logo.png"}}
  GET  /api/matrix/preview.png?scale=8  what the display shows
  POST /api/text        {"text": "工程", "color": "rainbow", "mode": "auto", "duration_s": 5, ...} (text.py)
  GET  /api/text        DELETE /api/text     GET /api/text/fonts
  GET  /api/media       POST /api/media/play {"source": "x.mp4", "loop": false, "volume": 1.0}
                        POST /api/media/stop
  GET  /api/audio       PUT /api/audio  {"volume": 1.0, "muted": false}
  POST /api/sound                       {"source": "startup" | "chime" | "file.wav", "volume": 1.0}
"""

import json
import logging
import os
import queue
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

log = logging.getLogger("erlink.api")

WEB_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "web")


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
        route = ROUTES.get((method, url.path.rstrip("/") or "/"))
        try:
            if route is None:
                raise ApiError(HTTPStatus.NOT_FOUND, f"no route {method} {url.path}")
            body = self._read_json() if method in ("POST", "PUT") else None
            result = route(self, query, body)
            if result is not None:
                self._json(result)
        except ApiError as e:
            self._json({"error": str(e)}, e.status)
        except (ValueError, RuntimeError, OSError) as e:
            self._json({"error": str(e)}, HTTPStatus.BAD_REQUEST)
        except (BrokenPipeError, ConnectionResetError):
            pass
        except Exception as e:  # noqa: BLE001 - report, keep serving
            log.exception("API %s %s", method, url.path)
            self._json({"error": f"internal error: {e}"}, HTTPStatus.INTERNAL_SERVER_ERROR)

    # ---- routes ----
    def index(self, q, body):
        path = os.path.join(WEB_DIR, "index.html")
        with open(path, "rb") as f:
            data = f.read()
        self._headers(HTTPStatus.OK, "text/html; charset=utf-8", len(data))
        self.wfile.write(data)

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

    def events(self, q, body):
        """Server-sent events: 'status' every second, plus 'vars', 'robot', 'log', 'event', 'tasks' as they come"""
        self._headers(HTTPStatus.OK, "text/event-stream", extra=(("Cache-Control", "no-cache"),
                                                                  ("Connection", "keep-alive")))
        sub = self.engine.debug.subscribe()
        try:
            self._sse("status", self.engine.status())
            next_status = time.monotonic() + 1.0
            while True:
                timeout = max(0.05, next_status - time.monotonic())
                try:
                    kind, data = sub.get(timeout=timeout)
                    self._sse(kind, data)
                except queue.Empty:
                    pass
                if time.monotonic() >= next_status:
                    next_status = time.monotonic() + 1.0
                    self._sse("status", self.engine.status())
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
    ("GET", "/"): Handler.index,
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
        log.info("API on http://%s:%d/api (dashboard: /)", host, port)

    def stop(self):
        self.httpd.shutdown()
        self.httpd.server_close()
