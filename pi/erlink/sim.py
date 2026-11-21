"""
MCU simulator: the MCU side of the link (Modules/pi_link) over TCP, to test the Pi daemon without the robot.

    python -m erlink.sim --listen 127.0.0.1:5555 --wav played.wav --preview
    python -m erlink --port socket://127.0.0.1:5555 --api-port 8766 --state sim_state.json

Behaves like the firmware: INFO every 100 ms while idle, STREAM_START -> ACK, A/B buffers paced by a real
time audio clock with credits (STATUS), END / timeout / overrun / bad header resets, strip config with the
same CRC, debug channel (fake watch variables, logs, tasks). --reboot-every simulates the relay power cycle.
"""

import argparse
import math
import os
import random
import select
import socket
import struct
import sys
import time
import wave

from . import protocol as P
from .config import DEFAULTS
from .matrix import Layout

RATE_MHZ = 36_000_000
PWM_TOP = 250
PACKET_MAX = 2816
SIDE_MAX = 64
MATRIX_LEDS = 512
STRIP_LEDS = 100


class SimMcu:
    def __init__(self, conn, args):
        self.conn = conn
        self.args = args
        self.layout = Layout(DEFAULTS["matrix"])
        self.wav = None
        if args.wav:
            self.wav = wave.open(args.wav, "wb")
            self.wav.setnchannels(1)
            self.wav.setsampwidth(1)
            self.wav.setframerate(RATE_MHZ // 1000)
        self.boot()

    # ---- boot / state ----
    def boot(self):
        self.t0 = time.monotonic()
        self.boot_id = random.randint(1, 0xFFFF)
        self.state = P.STATE_IDLE
        self.rx = bytearray()
        self.cmd_errors = 0
        self.cmd_count = 0
        self.rx_errors = 0
        self.underruns_total = 0
        self.strip_global = P.STRIP_GLOBAL.pack(1, 48, 1, 0)
        self.strip_segs = [P.STRIP_SEGMENT.pack(0, P.STRIP_MODES["rainbow"], 0, STRIP_LEDS, 24, 32, 255, 0,
                                                b"\xff\xff\xff", b"\0\0\0")]
        self.strip_segs += [bytes([i]) + bytes(15) for i in range(1, P.STRIP_MAX_SEGMENTS)]
        self.vars_period = 0.1
        self.desc_next = None
        self.last_vars = 0.0
        self.last_info = -1.0
        self.last_status = 0.0
        self.last_tasks = 0.0
        self.last_log = 0.0
        self.log_seq = 0
        self.power_state = P.POWER_ARMING
        self.power_events = 0
        self.frames_shown = 0
        self.matrix = bytes(MATRIX_LEDS * 3)
        # same names / types / raw units as Application/Src/robot_debug.cpp + pi_task.cpp
        self.var_defs = [
            ("clamp.closing", P.VAR_BOOL), ("clamp.online", P.VAR_BOOL), ("clamp.pos_rad", P.VAR_F32),
            ("clamp.speed", P.VAR_I16), ("clamp.current", P.VAR_I16), ("clamp.temp", P.VAR_U8),
            ("pitch.pos_rad", P.VAR_F32), ("pitch.target_rad", P.VAR_F32), ("pitch.online", P.VAR_BOOL),
            ("pitch.state", P.VAR_U8), ("pitch.torque", P.VAR_F32), ("pitch.temp", P.VAR_U8),
            ("roll.pos_rad", P.VAR_F32), ("roll.target_rad", P.VAR_F32), ("roll.bias_rad", P.VAR_F32),
            ("roll.online", P.VAR_BOOL), ("roll.out", P.VAR_I16), ("arm.attitude", P.VAR_U8),
            ("rc.state", P.VAR_U8)] + [(f"rc.ch{i}", P.VAR_U16) for i in range(10)] + [
            ("robot.enabled", P.VAR_BOOL), ("robot.inited", P.VAR_BOOL)] + [
            (f"{w}.{k}", t) for w in ("fl", "fr", "bl", "br")
            for k, t in (("speed", P.VAR_I16), ("current", P.VAR_I16), ("temp", P.VAR_U8))] + [
            ("sys.vin_mv", P.VAR_U16), ("sys.cpu_pm", P.VAR_U16), ("pilink.state", P.VAR_U8)]
        self.clamp_pos = 0.0
        self.last_physics = time.monotonic()
        self.log(1, "pilink: boot (simulator)")
        print(f"[sim] boot {self.boot_id:04x}")

    def uptime_ms(self):
        return int((time.monotonic() - self.t0) * 1000)

    def vin_mv(self):
        return 24100 + int(80 * math.sin(time.monotonic())) if self.power_state != P.POWER_OFF else 0

    # ---- TX ----
    def send(self, mtype, payload):
        frame = bytes((P.MSG_SOF, mtype, len(payload))) + payload
        frame += bytes((P.crc8(frame[1:]),))
        self.conn.sendall(frame)

    def log(self, level, text):
        self.log_seq += 1
        self._pending_logs = getattr(self, "_pending_logs", [])
        self._pending_logs.append(P.LOG_HDR.pack(level, 0, self.log_seq & 0xFFFF, 0) + text.encode()[:80])

    def strip_crc(self):
        seg_count = self.strip_global[2]
        return P.crc16(self.strip_global + b"".join(self.strip_segs[:seg_count]))

    def var_sig(self):
        data = b"".join(bytes((t,)) + n.encode() for n, t in self.var_defs)
        return P.crc16(data)

    def send_info(self):
        info = P.INFO.pack(P.PROTO_VERSION, self.state, self.boot_id, self.uptime_ms(), 0x03, self.power_state,
                           self.vin_mv(), PACKET_MAX, SIDE_MAX, PWM_TOP, RATE_MHZ, MATRIX_LEDS, STRIP_LEDS,
                           self.strip_crc(), self.rx_errors, self.underruns_total & 0xFFFF, 0, self.cmd_count,
                           123, self.power_events, len(self.var_defs), self.var_sig(), 0)
        self.send(P.MSG_INFO, info)

    def send_status(self):
        self.send(P.MSG_STATUS, P.STATUS.pack(self.play_seq & 0xFFFF, min(self.underruns, 0xFFFF), self.state, 0))

    def reset(self, reason, a=0, b=0):
        print(f"[sim] RESET {P.RESET_NAMES.get(reason, reason)}")
        if reason != P.RESET_END:
            self.rx_errors += 1
        self.send(P.MSG_RESET, P.RESET.pack(reason, a, b))
        self.state = P.STATE_IDLE
        self.rx = bytearray()
        self.last_info = -1.0

    # ---- commands ----
    def parse_commands(self, data, side=False):
        """'ER' frames from `data`; returns the bytes after a STREAM_START (dropped by the MCU)"""
        i = 0
        while i + P.CMD_OVERHEAD <= len(data):
            if data[i:i + 2] != P.CMD_SOF:
                i += 1
                continue
            ctype, n = data[i + 2], data[i + 3]
            if n > P.CMD_MAX_PAYLOAD:
                i += 1
                continue
            if i + P.CMD_OVERHEAD + n > len(data):
                break
            body = data[i + 2:i + 4 + n]
            if P.crc8(body) != data[i + 4 + n]:
                self.rx_errors += 1
                i += 1
                continue
            i += P.CMD_OVERHEAD + n
            if self.command(ctype, bytes(body[2:]), side):
                return b""
        return data[i:]

    def command(self, ctype, payload, side):
        if ctype == P.CMD_STREAM_START:
            if not side and len(payload) == P.STREAM_START.size:
                self.start_stream(*P.STREAM_START.unpack(payload))
                return True
            return False
        self.cmd_count += 1
        if ctype == P.CMD_STRIP_GLOBAL and len(payload) == 4:
            self.strip_global = payload
            print(f"[sim] strip global: enabled={payload[0]} brightness={payload[1]} segments={payload[2]}")
        elif ctype == P.CMD_STRIP_SEGMENT and len(payload) == 16 and payload[0] < P.STRIP_MAX_SEGMENTS:
            self.strip_segs[payload[0]] = payload
            f = P.STRIP_SEGMENT.unpack(payload)
            print(f"[sim] strip segment {f[0]}: {P.STRIP_MODE_NAMES.get(f[1], f[1])} start={f[2]} count={f[3]} "
                  f"speed={f[4]} param={f[5]} c1=#{f[8].hex()} c2=#{f[9].hex()}")
        elif ctype == P.CMD_DEBUG and len(payload) == 4:
            period, flags, _ = P.DEBUG_CONFIG.unpack(payload)
            self.vars_period = period / 1000.0 if period else 0.0
            if flags & P.DEBUG_SEND_DESC:
                self.desc_next = 0
            print(f"[sim] debug: period {period} ms, send desc {bool(flags & P.DEBUG_SEND_DESC)}")
        else:
            self.log(2, f"pilink: unknown command {ctype}")
        return False

    def start_stream(self, magic, size, led_bytes, n, side_max, _flags):
        ok = (magic == P.STREAM_MAGIC and led_bytes in (0, MATRIX_LEDS * 3) and n >= 16 and side_max <= SIDE_MAX
              and size == P.PKT_HDR_SIZE + side_max + led_bytes + n and size <= PACKET_MAX)
        if ok and led_bytes and n / (RATE_MHZ / 1000) < MATRIX_LEDS * 30e-6 + 400e-6:
            ok = False
        if not ok:
            self.send(P.MSG_RESET, P.RESET.pack(P.RESET_CONFIG, size, led_bytes))
            return
        self.size, self.led_bytes, self.n, self.side_max = size, led_bytes, n, side_max
        self.state = P.STATE_BUFFER
        self.rx = bytearray()
        self.rx_total = 0
        self.packets = {}
        self.play_seq = 0
        self.underruns = 0
        self.play_end = None
        self.last_rx = time.monotonic()
        self.send(P.MSG_ACK, P.ACK.pack(size, led_bytes, n, side_max, PWM_TOP, RATE_MHZ))
        print(f"[sim] stream: {size} B packets, {n} samples, {RATE_MHZ / 1000 / n:.2f} fps")

    # ---- stream ----
    def on_stream_bytes(self, data):
        self.last_rx = time.monotonic()
        self.rx += data
        self.rx_total += len(data)
        if self.rx_total > (self.play_seq + 2) * self.size:
            self.reset(P.RESET_OVERRUN)
            return
        while len(self.rx) >= self.size:
            seq = (self.rx_total - len(self.rx)) // self.size
            self.packets[seq] = bytes(self.rx[:self.size])
            del self.rx[:self.size]

    def start_packet(self, seq, at):
        pkt = self.packets.get(seq)
        if pkt is None or pkt[:2] != P.PKT_HDR or struct.unpack_from("<H", pkt, 2)[0] != seq & 0xFFFF:
            self.reset(P.RESET_HEADER)
            return False
        flags, side_len = pkt[4], pkt[5]
        if 0 < side_len <= self.side_max:
            self.parse_commands(pkt[P.PKT_HDR_SIZE:P.PKT_HDR_SIZE + side_len], side=True)
        led = pkt[P.PKT_HDR_SIZE + self.side_max:P.PKT_HDR_SIZE + self.side_max + self.led_bytes]
        if flags & P.PKT_FLAG_FRAME and self.led_bytes:
            self.matrix = led
            self.frames_shown += 1
        if self.wav:
            audio = pkt[P.PKT_HDR_SIZE + self.side_max + self.led_bytes:]
            self.wav.writeframes(bytes(min(255, d * 255 // PWM_TOP) for d in audio))
        self.play_end = at + self.n / (RATE_MHZ / 1000.0)
        self.end_flag = bool(flags & P.PKT_FLAG_END)
        self.state = P.STATE_PLAY
        return True

    def tick_stream(self, now):
        if self.state == P.STATE_PLAY and now >= self.play_end:
            done = self.play_seq
            self.packets.pop(done, None)
            self.play_seq += 1
            self.send_status()  # credit
            if self.end_flag:
                self.reset(P.RESET_END)
                return
            if self.rx_total >= (self.play_seq + 1) * self.size:
                self.start_packet(self.play_seq, self.play_end)  # gapless: the audio DMA restarts at once
            else:
                self.underruns += 1
                self.underruns_total += 1
                self.state = P.STATE_BUFFER
        if self.state == P.STATE_BUFFER:
            if self.rx_total >= (self.play_seq + 1) * self.size:
                self.start_packet(self.play_seq, now)
            elif now - self.last_rx > 0.5:
                self.reset(P.RESET_TIMEOUT)
                return
        if self.state != P.STATE_IDLE and now - self.last_status >= 0.1:
            self.last_status = now
            self.send_status()

    # ---- debug channel ----
    def robot_values(self):
        """Fake robot: the clamp closes for 4 s, opens for 4 s; it moves at 2 rad/s until it hits the stop"""
        now = time.monotonic()
        t = now - self.t0
        dt, self.last_physics = now - self.last_physics, now
        closing = int(t / 4) % 2 == 1
        target = 2.5 if closing else 0.0
        step = max(-2.0 * dt, min(2.0 * dt, target - self.clamp_pos))
        self.clamp_pos += step
        moving = abs(target - self.clamp_pos) > 1e-3
        speed = int(math.copysign(2.0 * 60 / (2 * math.pi) * 19.2, target - self.clamp_pos)) if moving else 0
        attitude = int(t / 6) % 5
        pitch_t, roll_t = [(-0.70, 0.0), (-2.0, 0.0), (-0.37, -1.57), (2.4, -3.14), (1.4, -3.14)][attitude]
        v = {"clamp.closing": closing, "clamp.online": True, "clamp.pos_rad": self.clamp_pos, "clamp.speed": speed,
             "clamp.current": 3400 if (closing and not moving) else (900 if moving else -500), "clamp.temp": 36,
             "pitch.pos_rad": pitch_t + 0.01 * math.sin(t * 3), "pitch.target_rad": pitch_t, "pitch.online": True,
             "pitch.state": 1, "pitch.torque": 0.4 + 0.1 * math.sin(t), "pitch.temp": 41,
             "roll.pos_rad": roll_t + 2.03 + 0.005 * math.sin(t * 5), "roll.target_rad": roll_t, "roll.bias_rad": 2.03,
             "roll.online": True, "roll.out": int(1200 * math.sin(t)), "arm.attitude": attitude,
             "rc.state": 1, "robot.enabled": int(t) % 20 < 15, "robot.inited": True,
             "sys.vin_mv": self.vin_mv(), "sys.cpu_pm": 123, "pilink.state": self.state}
        for i in range(10):
            v[f"rc.ch{i}"] = 1500 + int(400 * math.sin(t / 2 + i))
        for k, w in enumerate(("fl", "fr", "bl", "br")):
            v[f"{w}.speed"] = int(3000 * math.sin(t / 3 + k))
            v[f"{w}.current"] = int(2000 * math.sin(t / 3 + k))
            v[f"{w}.temp"] = 33 + k
        return v

    @staticmethod
    def pack_var(value, vtype):
        if vtype == P.VAR_F32:
            return struct.pack("<f", float(value))
        if vtype in (P.VAR_I8, P.VAR_I16, P.VAR_I32):
            return struct.pack("<i", int(value))
        return struct.pack("<I", int(value) & 0xFFFFFFFF)

    def tick_debug(self, now):
        for entry in getattr(self, "_pending_logs", []):
            hdr = bytearray(entry)
            struct.pack_into("<I", hdr, 4, self.uptime_ms())
            self.send(P.MSG_LOG, bytes(hdr))
        self._pending_logs = []
        if self.desc_next is not None:
            for _ in range(4):
                if self.desc_next >= len(self.var_defs):
                    self.desc_next = None
                    break
                name, vtype = self.var_defs[self.desc_next]
                self.send(P.MSG_VAR_DESC, P.VAR_DESC.pack(self.desc_next, vtype, len(self.var_defs), 0) + name.encode())
                self.desc_next += 1
        if self.vars_period and now - self.last_vars >= self.vars_period:
            self.last_vars = now
            vals = self.robot_values()
            raw = [self.pack_var(vals[n], t) for n, t in self.var_defs]
            up = self.uptime_ms()
            for first in range(0, len(raw), P.MSG_MAX_PAYLOAD // 4 - 2):  # same chunking as the MCU
                chunk = raw[first:first + P.MSG_MAX_PAYLOAD // 4 - 2]
                self.send(P.MSG_VARS, P.VARS_HDR.pack(first, len(chunk), 0, up) + b"".join(chunk))
        if now - self.last_tasks >= 2.0:
            self.last_tasks = now
            tasks = [("remoter", 180, 5), ("remoterToMotor", 150, 31), ("arm", 140, 22), ("canbus", 170, 15),
                     ("pilink", 120, 18), ("IDLE", 100, 909)]
            body = P.TASKS_HDR.pack(len(tasks), 0, 91, 2000) + b"".join(
                P.TASK_ENTRY.pack(n.encode()[:12], free, cpu) for n, free, cpu in tasks)
            self.send(P.MSG_TASKS, body)
        if now - self.last_log >= 10.0:
            self.last_log = now
            self.log(1, f"sim heartbeat, uptime {self.uptime_ms() // 1000} s")
        if self.power_state == P.POWER_ARMING and self.uptime_ms() > 500:
            self.power_state = P.POWER_GOOD
            self.power_events += 1
            self.send(P.MSG_EVENT, P.EVENT.pack(P.EVENT_POWER, P.POWER_GOOD, self.vin_mv(), self.uptime_ms()))

    def preview(self):
        lay = self.layout
        chan = (1, 0, 2)  # GRB on the wire
        rows = []
        for y in range(lay.height):
            row = []
            for x in range(lay.width):
                i = lay.index(x, y) * 3
                r, g, b = (min(255, self.matrix[i + chan.index(k)] * 6) for k in range(3))
                row.append(f"\x1b[48;2;{r};{g};{b}m  ")
            rows.append("".join(row) + "\x1b[0m")
        sys.stdout.write(f"\x1b[{lay.height + 1}A" if getattr(self, "_drawn", False) else "")
        sys.stdout.write("\n".join(rows) + f"\n[sim] frames {self.frames_shown}\n")
        sys.stdout.flush()
        self._drawn = True

    # ---- main loop ----
    def run(self):
        last_preview = 0.0
        next_reboot = time.monotonic() + self.args.reboot_every if self.args.reboot_every else None
        while True:
            now = time.monotonic()
            r, _, _ = select.select([self.conn], [], [], 0.001)
            if r:
                data = self.conn.recv(65536)
                if not data:
                    print("[sim] client closed")
                    return
                if self.state == P.STATE_IDLE:
                    self.rx += data
                    rest = self.parse_commands(self.rx)
                    if self.state == P.STATE_IDLE:
                        self.rx = bytearray(rest[-P.CMD_OVERHEAD - P.CMD_MAX_PAYLOAD:])
                else:
                    self.on_stream_bytes(data)
            if self.state != P.STATE_IDLE:
                self.tick_stream(now)
            info_period = 0.1 if self.state == P.STATE_IDLE else 0.5
            if now - self.last_info >= info_period:
                self.last_info = now
                self.send_info()
            self.tick_debug(now)
            if self.args.preview and now - last_preview > 0.2:
                last_preview = now
                self.preview()
            if next_reboot and now >= next_reboot:
                next_reboot = now + self.args.reboot_every
                time.sleep(0.3)  # relay open: silence
                self.boot()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--listen", default="127.0.0.1:5555")
    ap.add_argument("--wav", help="record the played audio (PWM duty as 8 bit PCM)")
    ap.add_argument("--preview", action="store_true", help="draw the matrix in the terminal")
    ap.add_argument("--reboot-every", type=float, default=0, help="simulate an MCU power cycle every N s")
    args = ap.parse_args()
    host, port = args.listen.rsplit(":", 1)
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, int(port)))
    srv.listen(1)
    print(f"[sim] MCU simulator on {host}:{port}  (python -m erlink --port socket://{host}:{port})")
    if os.name == "nt":
        os.system("")  # enable ANSI colors
    while True:
        conn, addr = srv.accept()
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        print(f"[sim] Pi connected from {addr}")
        mcu = SimMcu(conn, args)
        try:
            mcu.run()
        except (ConnectionError, OSError) as e:
            print(f"[sim] connection lost: {e}")
        finally:
            if mcu.wav:
                mcu.wav.close()
            conn.close()


if __name__ == "__main__":
    main()
