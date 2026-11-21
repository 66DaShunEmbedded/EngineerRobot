"""
Debug data from the MCU for the web page: watch variables, log lines, events, task statistics.
Readers poll the snapshots (JSON API) or subscribe to live updates (server-sent events).
"""

import collections
import queue
import threading
import time

from . import protocol as P
from .robot import RobotView


class DebugStore:
    def __init__(self, log_lines=500, events=200):
        self.lock = threading.Lock()
        self.var_names = {}  # index -> name
        self.var_types = {}  # index -> PL_VAR_*
        self.var_count = 0
        self.values = {}  # name -> value
        self.values_uptime_ms = None
        self.values_time = None
        self.logs = collections.deque(maxlen=log_lines)
        self.log_seq = 0  # local sequence, monotonic across MCU reboots (for ?since=)
        self.events = collections.deque(maxlen=events)
        self.event_seq = 0
        self.tasks = None
        self.robot_view = RobotView()
        self.robot = None  # structured robot status (robot.py), from the latest sample
        self.subscribers = []

    # ---- live updates ----
    def subscribe(self, maxsize=256):
        q = queue.Queue(maxsize=maxsize)
        with self.lock:
            self.subscribers.append(q)
        return q

    def unsubscribe(self, q):
        with self.lock:
            if q in self.subscribers:
                self.subscribers.remove(q)

    def publish(self, kind, data):
        with self.lock:
            subs = list(self.subscribers)
        for q in subs:
            try:
                q.put_nowait((kind, data))
            except queue.Full:  # slow client: drop, it catches up with the next snapshot
                pass

    # ---- watch variables ----
    def reset_vars(self):
        with self.lock:
            self.var_names.clear()
            self.var_types.clear()
            self.var_count = 0
            self.values.clear()

    def set_desc(self, index, var_type, count, name):
        with self.lock:
            self.var_names[index] = name
            self.var_types[index] = var_type
            self.var_count = count

    def missing_desc(self):
        with self.lock:
            return self.var_count == 0 or len(self.var_names) < self.var_count

    def set_values(self, first, raw_values, uptime_ms):
        out = {}
        with self.lock:
            for i, raw in enumerate(raw_values):
                idx = first + i
                name = self.var_names.get(idx)
                if name is None:
                    continue  # description not received yet (asked for): skip rather than guess the type
                v = P.decode_var(self.var_types[idx], raw)
                self.values[name] = v
                out[name] = v
            self.values_uptime_ms = uptime_ms
            self.values_time = time.time()
            snapshot = dict(self.values)
        if not out:
            return
        self.publish("vars", {"uptime_ms": uptime_ms, "values": out})
        robot = self.robot_view.update(snapshot, uptime_ms)
        with self.lock:
            self.robot = robot
        self.publish("robot", robot)

    def robot_snapshot(self):
        with self.lock:
            return self.robot

    def vars_snapshot(self):
        with self.lock:
            return {"uptime_ms": self.values_uptime_ms, "time": self.values_time,
                    "types": {self.var_names[i]: P.VAR_TYPE_NAMES.get(t, "?") for i, t in self.var_types.items()
                              if i in self.var_names},
                    "values": dict(self.values)}

    # ---- logs / events / tasks ----
    def add_log(self, level, mcu_seq, uptime_ms, text, source="mcu"):
        with self.lock:
            self.log_seq += 1
            entry = {"seq": self.log_seq, "mcu_seq": mcu_seq, "time": time.time(), "uptime_ms": uptime_ms,
                     "level": P.LOG_LEVEL_NAMES.get(level, str(level)), "source": source, "text": text}
            self.logs.append(entry)
        self.publish("log", entry)

    def logs_since(self, since=0, limit=200):
        with self.lock:
            out = [e for e in self.logs if e["seq"] > since]
        return out[-limit:]

    def add_event(self, kind, **data):
        with self.lock:
            self.event_seq += 1
            entry = {"seq": self.event_seq, "time": time.time(), "kind": kind, **data}
            self.events.append(entry)
        self.publish("event", entry)
        return entry

    def events_since(self, since=0, limit=200):
        with self.lock:
            out = [e for e in self.events if e["seq"] > since]
        return out[-limit:]

    def set_tasks(self, tasks):
        tasks["time"] = time.time()
        with self.lock:
            self.tasks = tasks
        self.publish("tasks", tasks)
