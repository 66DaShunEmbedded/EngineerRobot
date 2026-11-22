"""
Score calculator for the ENTERPRIZE RM2027 Internal competition (rule book v1.1 in ExDocs/):
section 3.4 scoring, 3.3 penalties, 3.2.1 round phases, 5.1.4 group stage bonus points.

The monitor enters what the referees award (dashboard: Monitor > Match). Every entry is an event and the
totals are always recomputed from the list, so a wrong entry can simply be removed, and rules that act
backwards stay right (touching the CV device voids the vision points even if they were entered earlier).
One round (3:50) at a time; finished rounds go to the match history (BO1 / BO3). Kept in the state file,
so restarting the daemon mid-round loses nothing.

ScoreScene shows the totals on the LED display (scene type "score").
"""

import copy
import threading
import time

from .matrix import Scene

TEAMS = ("red", "blue")

RULES = {
    "source": "ENTERPRIZE RM2027 Internal rule book v1.1",
    "round_s": 230,
    "phases": [
        {"id": "protect", "label": "Protection time", "start": 0, "end": 30, "hint": "Stay in your own half"},
        {"id": "free", "label": "Free time", "start": 30, "end": 210, "hint": "Whole field and ramps open"},
        {"id": "end", "label": "End time", "start": 210, "end": 230, "hint": "Back to your own half, ramps closed"},
    ],
    # 3.4.1: points for exchange levels 1 / 2 / 3
    "ores": {
        "silver": {"label": "Silver ore", "points": [10, 15, 25], "bonus": True},
        "gold": {"label": "Gold ore", "points": [15, 35, 55], "bonus": False},
    },
    # 3.4.1: x2, silver ores only, the two do not stack
    "bonuses": {
        "upgrade": {"label": "Upgraded by AR", "factor": 2,
                    "hint": "Big ball inside the ore when exchanged, own upgrade zone open"},
        "ramp": {"label": "Taken over the ramp", "factor": 2,
                 "hint": "Taken from the other side and carried back"},
    },
    # 3.4.2
    "vision": {
        "color": {"label": "Color recognition", "points": 10},
        "angle": {"label": "Angle recognition", "points": 30},
    },
    # 3.4.2: only the first completed drop task scores; 3.2.2: a low difficulty AR does not open the zone
    "ar_tasks": {
        "low": {"label": "Low difficulty", "points": 10, "opens_zone": False},
        "standard": {"label": "Standard", "points": 40, "opens_zone": True},
        "balanced": {"label": "Balanced", "points": 80, "opens_zone": True},
    },
    # 3.3.1 / 3.3.2
    "penalties": {
        "zone_violation": {"label": "Restricted zone", "points": -15, "hint": "ER stays in a restricted zone, also 30 s stop"},
        "zone_contact": {"label": "Contact in zone", "points": -20,
                         "hint": "Touched the other robot inside its restricted zone"},
        "ramming": {"label": "Ramming", "points": -20, "hint": "Hit the other robot at speed"},
        "blocking": {"label": "Blocking", "points": -10, "per_second": True,
                     "hint": "Per second of contact after the first 3 s"},
        "vision_touch": {"label": "CV device touched", "points": -5, "voids_vision": True,
                         "hint": "No vision points this round"},
        "ar_retrieval": {"label": "AR picked up early", "points": -5, "first_is_warning": True, "round_cap": -20,
                         "hint": "First time in a match is a warning, at most -20 per round"},
    },
    "gold_ores": 4,
    "league_bonus": {"ores": 10, "balls": 2},  # 5.1.4: +1 group point each
}

_ORES = RULES["ores"]
_PENALTIES = RULES["penalties"]


def phase_of(elapsed, running):
    if elapsed <= 0 and not running:
        return "ready"
    for p in RULES["phases"]:
        if elapsed < p["end"]:
            return p["id"]
    return "over"


def describe(e):
    """Short text of an event for logs"""
    k = e["kind"]
    if k == "exchange":
        bonus = {"upgrade": ", upgraded", "ramp": ", over the ramp"}.get(e.get("bonus"), "")
        return f"{_ORES[e['ore']]['label']} level {e['level']}{bonus}"
    if k == "vision":
        return RULES["vision"][e["task"]]["label"]
    if k == "ar_task":
        return f"AR drop task ({RULES['ar_tasks'][e['level']]['label'].lower()})"
    if k == "zone":
        return "Upgrade zone opened" if e["open"] else "Upgrade zone closed"
    if k == "ball":
        return "Correct ball drop"
    if k == "penalty":
        p = _PENALTIES[e["type"]]
        return f"{p['label']} ({e['seconds']} s)" if p.get("per_second") else p["label"]
    if k == "adjust":
        return f"Adjustment: {e['note']}" if e.get("note") else "Adjustment"
    if k == "gold_lost":
        return "Gold ore out of the field"
    return k


NOTES = {"zone_not_open": "upgrade zone was not open", "vision_void": "void: CV device touched",
         "first_only": "only the first drop task scores", "warning": "warning",
         "cap": "cap reached (%d per round)" % _PENALTIES["ar_retrieval"]["round_cap"]}


def compute(events, warned_at_start):
    """Totals per team from the events (in entry order). Every event gets its points / notes."""
    teams = {}
    for t in TEAMS:
        teams[t] = {
            "total": 0, "er": 0, "ar": 0, "penalty": 0, "adjust": 0,
            "exchanges": {o: [0, 0, 0] for o in _ORES}, "ores": 0, "bonus": {b: 0 for b in RULES["bonuses"]},
            "vision": {v: False for v in RULES["vision"]}, "vision_void": False,
            "ar_task": None, "zone_open": False, "zone_manual": None, "balls": 0,
            "penalties": {p: 0 for p in _PENALTIES}, "warned": bool(warned_at_start.get(t)), "retrieval_points": 0,
        }
        teams[t]["vision_void"] = any(e["kind"] == "penalty" and e.get("team") == t
                                      and _PENALTIES[e["type"]].get("voids_vision") for e in events)
    gold = {"total": RULES["gold_ores"], "red": 0, "blue": 0, "lost": 0}
    out = []
    for e in events:
        k, T = e["kind"], teams.get(e.get("team"))
        pts, note = 0, None  # note: id (NOTES), translated by the pages
        if k == "exchange":
            pts = _ORES[e["ore"]]["points"][e["level"] - 1]
            if e.get("bonus"):
                pts *= RULES["bonuses"][e["bonus"]]["factor"]
                T["bonus"][e["bonus"]] += 1
                if e["bonus"] == "upgrade" and not _zone_open(T):
                    note = "zone_not_open"
            T["er"] += pts
            T["exchanges"][e["ore"]][e["level"] - 1] += 1
            T["ores"] += 1
            if e["ore"] == "gold":
                gold[e["team"]] += 1
        elif k == "vision":
            T["vision"][e["task"]] = True
            if T["vision_void"]:
                note = "vision_void"
            else:
                pts = RULES["vision"][e["task"]]["points"]
            T["ar"] += pts
        elif k == "ar_task":
            if T["ar_task"] is None:
                T["ar_task"] = e["level"]
                pts = RULES["ar_tasks"][e["level"]]["points"]
                T["ar"] += pts
            else:
                note = "first_only"
        elif k == "zone":
            T["zone_manual"] = bool(e["open"])
        elif k == "ball":
            T["balls"] += 1
        elif k == "penalty":
            p = _PENALTIES[e["type"]]
            T["penalties"][e["type"]] += 1
            if p.get("per_second"):
                pts = p["points"] * e["seconds"]
            elif p.get("first_is_warning") and not T["warned"]:
                T["warned"] = True
                note = "warning"
            elif p.get("round_cap") is not None:
                pts = max(p["points"], p["round_cap"] - T["retrieval_points"])  # negative numbers
                pts = min(pts, 0)
                T["retrieval_points"] += pts
                if pts == 0:
                    note = "cap"
            else:
                pts = p["points"]
            T["penalty"] += pts
        elif k == "adjust":
            pts = e["points"]
            T["adjust"] += pts
        elif k == "gold_lost":
            gold["lost"] += 1
        out.append({**e, "points": pts, "note_id": note, "note": NOTES.get(note), "text": describe(e)})
    for t in TEAMS:
        T = teams[t]
        T["zone_open"] = _zone_open(T)
        T["total"] = T["er"] + T["ar"] + T["penalty"] + T["adjust"]
        T["league"] = {"ores": T["ores"] >= RULES["league_bonus"]["ores"],
                       "balls": T["balls"] >= RULES["league_bonus"]["balls"]}
        del T["retrieval_points"]
    gold["left"] = gold["total"] - gold["red"] - gold["blue"] - gold["lost"]
    return teams, gold, out


def _zone_open(T):
    if T["zone_manual"] is not None:
        return T["zone_manual"]
    return T["ar_task"] is not None and RULES["ar_tasks"][T["ar_task"]]["opens_zone"]


class ScoreBoard:
    """Thread safe. Every change: saved to the state file, on_change(snapshot) (server-sent event)."""

    def __init__(self, state=None, on_change=None):
        self.state = state
        self.on_change = on_change
        self.lock = threading.RLock()
        self.version = 0  # +1 per change; with `instance` (daemon start) pages can drop stale copies
        self.instance = int(time.time() * 1000)
        self._reset()
        saved = state.get("score") if state is not None else None
        if saved:
            self._load(saved)
        self._update_totals()

    def _update_totals(self):
        teams = self._computed()[0]
        self._totals = (teams["red"]["total"], teams["blue"]["total"])  # read by the display without the lock

    def _reset(self):
        self.match = {"label": "", "teams": {"red": "Red", "blue": "Blue"}, "us": None, "history": [],
                      "warned": {t: False for t in TEAMS}}
        self.round = self._new_round(1)
        self.next_id = 1
        self.running = False
        self.elapsed = 0.0  # s while stopped; while running: the elapsed time at t0
        self.t0 = 0.0
        self._cache = None

    # ---- persistence ----
    def _new_round(self, number):
        return {"number": number, "events": [], "warned_at_start": dict(self.match["warned"])}

    def _load(self, saved):
        try:
            m = saved["match"]
            self.match.update({k: m[k] for k in ("label", "teams", "us", "history", "warned") if k in m})
            self.round = {"number": int(saved["round"]["number"]), "events": list(saved["round"]["events"]),
                          "warned_at_start": dict(saved["round"].get("warned_at_start", {}))}
            self.next_id = int(saved.get("next_id", 1))
            c = saved.get("clock", {})
            self.elapsed = max(0.0, min(float(RULES["round_s"]), float(c.get("elapsed", 0.0))))
            if c.get("running"):  # the round went on while the daemon was down
                self.elapsed += max(0.0, time.time() - float(c.get("wall", time.time())))
                self.running = self.elapsed < RULES["round_s"]
                self.t0 = time.monotonic()
                if not self.running:
                    self.elapsed = float(RULES["round_s"])
            compute(self.round["events"], self.round["warned_at_start"])  # checks the saved events
        except (KeyError, TypeError, ValueError, IndexError, AttributeError):
            self._reset()  # unusable: start fresh (the file is overwritten on the next change only)

    def _dump(self):
        return {"match": self.match, "round": self.round, "next_id": self.next_id,
                "clock": {"running": self.running, "elapsed": self._elapsed(), "wall": time.time()}}

    def _changed(self):
        self.version += 1
        self._cache = None
        self._update_totals()
        if self.state is not None:
            self.state.set("score", self._dump())
        snap = self.snapshot()
        if self.on_change:
            self.on_change(snap)
        return snap

    # ---- clock ----
    def _elapsed(self):
        if not self.running:
            return self.elapsed
        e = self.elapsed + time.monotonic() - self.t0
        if e >= RULES["round_s"]:  # the round is over: the clock stops by itself
            self.running, self.elapsed = False, float(RULES["round_s"])
            return self.elapsed
        return e

    def clock(self, action, value=None):
        with self.lock:
            e = self._elapsed()
            if action == "start" or (action == "toggle" and not self.running):
                if e >= RULES["round_s"]:
                    raise ValueError("the round is over: end it or reset the clock")
                self.elapsed, self.t0, self.running = e, time.monotonic(), True
            elif action == "pause" or action == "toggle":
                self.elapsed, self.running = e, False
            elif action == "reset":
                self.elapsed, self.running = 0.0, False
            elif action in ("set", "nudge"):
                v = float(value or 0) + (e if action == "nudge" else 0.0)
                self.elapsed, self.t0 = max(0.0, min(float(RULES["round_s"]), v)), time.monotonic()
            else:
                raise ValueError("action: start, pause, toggle, reset, set or nudge")
            return self._changed()

    def clock_state(self):
        """(elapsed s, running, phase) for the display: no lock, changes nothing (30 fps stream thread)"""
        running, elapsed, t0 = self.running, self.elapsed, self.t0
        e = min(float(RULES["round_s"]), elapsed + (time.monotonic() - t0 if running else 0.0))
        running = running and e < RULES["round_s"]
        return e, running, phase_of(e, running)

    # ---- events ----
    def _computed(self):
        if self._cache is None:
            self._cache = compute(self.round["events"], self.round["warned_at_start"])
        return self._cache

    def add(self, ev):
        with self.lock:
            e = self._validate(dict(ev))
            el = self._elapsed()
            e.update(id=self.next_id, at=round(time.time(), 2),
                     t=round(el, 1) if (self.running or el > 0) else None)
            self.next_id += 1
            self.round["events"].append(e)
            self._sync_warned()
            return self._changed()

    def _sync_warned(self):
        """The 'AR picked up early' warning holds for the whole match: carried into the next round"""
        self._cache = None
        teams = self._computed()[0]
        self.match["warned"] = {t: teams[t]["warned"] for t in TEAMS}

    def remove(self, event_id=None, team=None):
        """Removes one event: by id, else the newest of `team`, else the newest"""
        with self.lock:
            evs = self.round["events"]
            idx = None
            for i in range(len(evs) - 1, -1, -1):
                if (event_id is not None and evs[i]["id"] == int(event_id)) or \
                        (event_id is None and (team is None or evs[i].get("team") == team)):
                    idx = i
                    break
            if idx is None:
                raise ValueError("nothing to remove" if event_id is None else f"no entry {event_id}")
            evs.pop(idx)
            self._sync_warned()
            return self._changed()

    def _validate(self, ev):
        kind = ev.get("kind")
        team = ev.get("team")
        teams, gold, _ = self._computed()
        out = {"kind": kind}
        if kind != "gold_lost":
            if team not in TEAMS:
                raise ValueError("team must be red or blue")
            out["team"] = team
            T = teams[team]
        if kind == "exchange":
            ore, bonus = ev.get("ore"), ev.get("bonus") or None
            try:
                level = int(ev.get("level", 0))
            except (TypeError, ValueError):
                level = 0
            if ore not in _ORES:
                raise ValueError("ore must be silver or gold")
            if level not in (1, 2, 3):
                raise ValueError("level must be 1, 2 or 3")
            if bonus is not None:
                if bonus not in RULES["bonuses"]:
                    raise ValueError("bonus must be upgrade or ramp")
                if not _ORES[ore]["bonus"]:
                    raise ValueError("gold ores get no bonus (rule 3.4.1)")
                if bonus == "upgrade" and not T["zone_open"]:
                    raise ValueError(f"the {team} upgrade zone is not open yet: enter the AR drop task first "
                                     "(or open the zone by hand)")
            if ore == "gold" and gold["left"] <= 0:
                raise ValueError("no gold ore left on the central island")
            out.update(ore=ore, level=level, bonus=bonus)
        elif kind == "vision":
            task = ev.get("task")
            if task not in RULES["vision"]:
                raise ValueError("task must be color or angle")
            if T["vision"][task]:
                raise ValueError(f"{RULES['vision'][task]['label']} is already counted for {team}")
            out["task"] = task
        elif kind == "ar_task":
            level = ev.get("level")
            if level not in RULES["ar_tasks"]:
                raise ValueError("level must be low, standard or balanced")
            if T["ar_task"] is not None:
                raise ValueError(f"the first drop task of {team} is already counted; remove it to change it")
            out["level"] = level
        elif kind == "zone":
            out["open"] = bool(ev.get("open", True))
        elif kind == "ball":
            pass
        elif kind == "penalty":
            ptype = ev.get("type")
            if ptype not in _PENALTIES:
                raise ValueError(f"type must be one of {', '.join(_PENALTIES)}")
            out["type"] = ptype
            if _PENALTIES[ptype].get("per_second"):
                try:
                    s = int(ev.get("seconds", 1))
                except (TypeError, ValueError):
                    s = 0
                if not 1 <= s <= 600:
                    raise ValueError("seconds must be 1..600")
                out["seconds"] = s
        elif kind == "adjust":
            try:
                pts = int(ev.get("points", 0))
            except (TypeError, ValueError):
                pts = 0
            if pts == 0 or abs(pts) > 1000:
                raise ValueError("points must be a non-zero whole number (at most 1000)")
            out["points"] = pts
            out["note"] = str(ev.get("note") or "")[:80]
        elif kind == "gold_lost":
            if gold["left"] <= 0:
                raise ValueError("no gold ore left on the central island")
        else:
            raise ValueError(f"unknown kind {kind!r}")
        return out

    # ---- match ----
    def setup(self, params):
        with self.lock:
            if "teams" in params:
                for t in TEAMS:
                    name = (params["teams"] or {}).get(t)
                    if name is not None:
                        self.match["teams"][t] = str(name).strip()[:24] or t.capitalize()
            if "us" in params:
                if params["us"] not in (None, "", *TEAMS):
                    raise ValueError("us must be red, blue or null")
                self.match["us"] = params["us"] or None
            if "label" in params:
                self.match["label"] = str(params["label"] or "").strip()[:60]
            return self._changed()

    def end_round(self, winner=None):
        """Archives this round (winner: by score unless given, e.g. after overtime) and starts the next one"""
        with self.lock:
            teams, _, _ = self._computed()
            r, b = teams["red"]["total"], teams["blue"]["total"]
            if winner is None:
                winner = "red" if r > b else "blue" if b > r else "draw"
            if winner not in (*TEAMS, "draw"):
                raise ValueError("winner must be red, blue or draw")
            self.match["history"].append({"round": self.round["number"], "red": r, "blue": b, "winner": winner,
                                          "ores": {t: teams[t]["ores"] for t in TEAMS},
                                          "balls": {t: teams[t]["balls"] for t in TEAMS},
                                          "at": round(time.time())})
            self.round = self._new_round(self.round["number"] + 1)
            self.elapsed, self.running = 0.0, False
            return self._changed()

    def new_match(self):
        with self.lock:
            self.match.update(history=[], warned={t: False for t in TEAMS})
            self.round = self._new_round(1)
            self.elapsed, self.running = 0.0, False
            return self._changed()

    # ---- read ----
    def snapshot(self):
        with self.lock:
            teams, gold, events = self._computed()
            e = self._elapsed()
            r, b = teams["red"]["total"], teams["blue"]["total"]
            wins = {t: sum(1 for h in self.match["history"] if h["winner"] == t) for t in TEAMS}
            return copy.deepcopy({
                "version": self.version,
                "instance": self.instance,
                "match": {**self.match, "wins": wins},
                "round": {"number": self.round["number"]},
                "clock": {"running": self.running, "elapsed_s": round(e, 2), "round_s": RULES["round_s"],
                          "phase": phase_of(e, self.running)},
                "teams": teams,
                "gold": gold,
                "leader": "red" if r > b else "blue" if b > r else None,
                "events": events,
            })

    def totals(self):
        """(red, blue) totals for the display: no lock (replaced as a whole on every change)"""
        return self._totals


# =====================================================================================================
# Display scene: both totals in the team colors, a bar of the remaining round time at the bottom
# =====================================================================================================
FONT_5X7 = {
    "0": ("01110", "10001", "10011", "10101", "11001", "10001", "01110"),
    "1": ("00100", "01100", "00100", "00100", "00100", "00100", "01110"),
    "2": ("01110", "10001", "00001", "00010", "00100", "01000", "11111"),
    "3": ("11111", "00010", "00100", "00010", "00001", "10001", "01110"),
    "4": ("00010", "00110", "01010", "10010", "11111", "00010", "00010"),
    "5": ("11111", "10000", "11110", "00001", "00001", "10001", "01110"),
    "6": ("00110", "01000", "10000", "11110", "10001", "10001", "01110"),
    "7": ("11111", "00001", "00010", "00100", "01000", "01000", "01000"),
    "8": ("01110", "10001", "10001", "01110", "10001", "10001", "01110"),
    "9": ("01110", "10001", "10001", "01111", "00001", "00010", "01100"),
    "-": ("00000", "00000", "00000", "11111", "00000", "00000", "00000"),
}
FONT_3X5 = {
    "0": ("111", "101", "101", "101", "111"), "1": ("010", "110", "010", "010", "111"),
    "2": ("111", "001", "111", "100", "111"), "3": ("111", "001", "111", "001", "111"),
    "4": ("101", "101", "111", "001", "001"), "5": ("111", "100", "111", "001", "111"),
    "6": ("111", "100", "111", "101", "111"), "7": ("111", "001", "001", "001", "001"),
    "8": ("111", "101", "111", "101", "111"), "9": ("111", "101", "111", "001", "111"),
    "-": ("000", "000", "111", "000", "000"), ":": ("0", "1", "0", "1", "0"),
}
TEAM_RGB = {"red": (255, 24, 24), "blue": (24, 80, 255)}
PHASE_RGB = {"protect": (0, 170, 255), "free": (150, 150, 150), "end": (255, 110, 0)}


def text_width(text, font):
    return sum(len(font[c][0]) for c in text if c in font) + max(0, len(text) - 1)


def draw_text(buf, fw, fh, x, y, text, font, rgb):
    for ch in text:
        glyph = font.get(ch)
        if glyph is None:
            x += 3
            continue
        for gy, row in enumerate(glyph):
            py = y + gy
            if not 0 <= py < fh:
                continue
            for gx, bit in enumerate(row):
                px = x + gx
                if bit == "1" and 0 <= px < fw:
                    i = (py * fw + px) * 3
                    buf[i:i + 3] = bytes(rgb)
        x += len(glyph[0]) + 1
    return x


class ScoreScene(Scene):
    """{"type": "score", "bar": true, "duration_s": 5 (optional: temporary)}"""

    kind = "score"
    LEFT = 4  # keep the top-left corner free for the clamp indicator

    def __init__(self, layout, params, board):
        super().__init__(layout, params)
        if board is None:
            raise ValueError("no score board")
        self.board = board
        self.bar = bool(self.params.get("bar", True))
        self.key = None
        self.base = None

    def _render(self, red, blue):
        fw, fh = self.layout.frame_w, self.layout.frame_h
        buf = bytearray(fw * fh * 3)
        if fh >= 15:  # one total per line
            half = fh // 2
            for i, (team, value) in enumerate((("red", red), ("blue", blue))):
                s = str(value)
                w = text_width(s, FONT_5X7)
                x = max(self.LEFT, (fw - w) // 2) if w <= fw - self.LEFT else fw - w
                draw_text(buf, fw, fh, x, i * half + max(0, (half - 1 - 7) // 2), s, FONT_5X7, TEAM_RGB[team])
        else:  # one line: red:blue
            parts = ((str(red), TEAM_RGB["red"]), (":", (90, 90, 90)), (str(blue), TEAM_RGB["blue"]))
            w = sum(text_width(s, FONT_3X5) for s, _ in parts) + 2
            x = max(self.LEFT, (fw - w) // 2)
            for s, rgb in parts:
                x = draw_text(buf, fw, fh, x, max(0, (fh - 5) // 2), s, FONT_3X5, rgb)
        return buf

    def frame(self, now):
        key = self.board.totals()
        if key != self.key:
            self.key, self.base = key, self._render(*key)
        if not self.bar or self.layout.frame_h < 15:
            return bytes(self.base)
        elapsed, running, phase = self.board.clock_state()
        if phase not in PHASE_RGB:
            return bytes(self.base)
        fw, fh = self.layout.frame_w, self.layout.frame_h
        left = 1.0 - elapsed / RULES["round_s"]
        n = max(1, int(fw * left + 0.5))
        rgb = PHASE_RGB[phase]
        if not running and int(now * 2) % 2:  # paused: the bar blinks
            rgb = tuple(c // 4 for c in rgb)
        buf = bytearray(self.base)
        row = (fh - 1) * fw * 3
        buf[row:row + n * 3] = bytes(rgb) * n
        return bytes(buf)
