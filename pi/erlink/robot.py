"""
Robot status for the web page, computed here from the MCU's raw watch variables
(Application/Src/robot_debug.cpp: names and raw units must stay in sync with this file).

GET /api/robot, and the 'robot' server-sent event after every variable sample:

  clamp : state offline / open / opening / closing / closed, command, position, speed, current, temperature
  arm   : pitch / roll angle + target in degrees, preset attitude, motor online / state
  remote: link state, robot enabled, channels
  wheels: fl fr bl br speed, current, temperature
"""

import math
import time

RAD_TO_DEG = 180.0 / math.pi
M3508_RATIO = 3591.0 / 187.0          # rotor turns per output turn
M3508_AMPS = 20.0 / 16384.0           # raw current -> A
CLAMP_STILL_RPM = 50                  # |rotor rpm| below this = not moving
CLAMP_STILL_SAMPLES = 2               # ... for this many samples in a row (100 ms each by default)

DM_STATES = {0: "disabled", 1: "enabled", 8: "over-voltage", 9: "under-voltage", 10: "over-current",
             11: "MOS over-temperature", 12: "rotor over-temperature", 13: "lost communication", 14: "overload"}
RC_STATES = {0: "init", 1: "ok", 2: "disconnected"}


def _r(x, nd=2):
    return None if x is None else round(float(x), nd)


class RobotView:
    def __init__(self):
        self.still_samples = 0
        self.last_uptime = None

    def update(self, v, uptime_ms):
        """v: {name: value} of all watch variables. Returns the structured status (keys missing in v -> None)."""
        g = v.get
        out = {"uptime_ms": uptime_ms, "time": time.time()}
        new_sample = uptime_ms != self.last_uptime  # one sample may arrive in several VARS messages
        self.last_uptime = uptime_ms

        # ---- clamp ----
        if "clamp.online" in v:
            online = bool(g("clamp.online"))
            closing = bool(g("clamp.closing"))
            speed = g("clamp.speed") or 0
            if new_sample:
                self.still_samples = self.still_samples + 1 if abs(speed) < CLAMP_STILL_RPM else 0
            still = self.still_samples >= CLAMP_STILL_SAMPLES
            if not online:
                state = "offline"
            elif closing:
                state = "closed" if still else "closing"  # closed = gripping an ore, or fully closed
            else:
                state = "open" if still else "opening"
            pos = g("clamp.pos_rad")
            cur = g("clamp.current")
            out["clamp"] = {"state": state, "command": "catch" if closing else "release", "online": online,
                            "moving": not still,
                            "position_deg": _r(pos * RAD_TO_DEG if pos is not None else None, 1),
                            "speed_rpm": _r(speed / M3508_RATIO, 1), "rotor_rpm": speed,
                            "current_a": _r(cur * M3508_AMPS if cur is not None else None),
                            "temperature_c": g("clamp.temp")}

        # ---- arm ----
        if "pitch.pos_rad" in v or "roll.pos_rad" in v:
            pitch, pitch_t = g("pitch.pos_rad"), g("pitch.target_rad")
            roll, roll_t, bias = g("roll.pos_rad"), g("roll.target_rad"), g("roll.bias_rad") or 0.0
            dm = g("pitch.state")
            out["arm"] = {
                "pitch_deg": _r(pitch * RAD_TO_DEG if pitch is not None else None, 1),
                "pitch_target_deg": _r(pitch_t * RAD_TO_DEG if pitch_t is not None else None, 1),
                "roll_deg": _r((roll - bias) * RAD_TO_DEG if roll is not None else None, 1),
                "roll_target_deg": _r(roll_t * RAD_TO_DEG if roll_t is not None else None, 1),
                "attitude": g("arm.attitude"),
                "pitch_online": bool(g("pitch.online")) if "pitch.online" in v else None,
                "roll_online": bool(g("roll.online")) if "roll.online" in v else None,
                "pitch_motor_state": None if dm is None else DM_STATES.get(dm, f"code {dm}"),
                "pitch_torque_nm": _r(g("pitch.torque")),
                "pitch_temperature_c": g("pitch.temp"),
                "roll_output": g("roll.out"),
            }

        # ---- remote ----
        if "rc.state" in v:
            chans = []
            for i in range(14):
                if f"rc.ch{i}" not in v:
                    break
                chans.append(v[f"rc.ch{i}"])
            out["remote"] = {"state": RC_STATES.get(g("rc.state"), g("rc.state")), "enabled": g("robot.enabled"),
                             "inited": g("robot.inited"), "channels": chans}

        # ---- wheels ----
        wheels = {}
        for w in ("fl", "fr", "bl", "br"):
            if f"{w}.speed" in v:
                cur = g(f"{w}.current")
                wheels[w] = {"speed_rpm": _r(g(f"{w}.speed") / M3508_RATIO, 1), "rotor_rpm": g(f"{w}.speed"),
                             "current_a": _r(cur * M3508_AMPS if cur is not None else None),
                             "temperature_c": g(f"{w}.temp")}
        if wheels:
            out["wheels"] = wheels
        return out
