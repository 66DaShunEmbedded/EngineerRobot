"""
Pi <-> MCU link protocol. Mirror of Modules/pi_link/pi_link_protocol.h: keep both in sync and bump
PROTO_VERSION on both sides when the wire format changes (the MCU reports its version in INFO).

All multi-byte fields little endian, crc8 = CRC-8/SMBUS (poly 0x07, init 0).
"""

import binascii
import struct

PROTO_VERSION = 1
BAUD = 2_000_000

# ---- Pi -> MCU command frames: 'E' 'R' | type | len | payload | crc8(type, len, payload) ----
CMD_SOF = b"ER"
CMD_OVERHEAD = 5
CMD_MAX_PAYLOAD = 48

CMD_STREAM_START = 0x10
CMD_STRIP_GLOBAL = 0x20
CMD_STRIP_SEGMENT = 0x21
CMD_DEBUG = 0x30

STREAM_MAGIC = 0x5354

# ---- Pi -> MCU stream packets: A5 5A | seq u16 | flags | side_len | side[side_max] | led | audio ----
PKT_HDR = b"\xA5\x5A"
PKT_HDR_SIZE = 6
PKT_FLAG_FRAME = 0x01
PKT_FLAG_END = 0x02

# ---- MCU -> Pi messages: A5 | type | len | payload | crc8(type, len, payload) ----
MSG_SOF = 0xA5
MSG_OVERHEAD = 4
MSG_MAX_PAYLOAD = 200

MSG_INFO = 0x01
MSG_ACK = 0x02
MSG_STATUS = 0x03
MSG_RESET = 0x04
MSG_EVENT = 0x05
MSG_TASKS = 0x06
MSG_LOG = 0x07
MSG_VAR_DESC = 0x08
MSG_VARS = 0x09
MSG_TYPES = {MSG_INFO, MSG_ACK, MSG_STATUS, MSG_RESET, MSG_EVENT, MSG_TASKS, MSG_LOG, MSG_VAR_DESC, MSG_VARS}

STATE_IDLE, STATE_BUFFER, STATE_PLAY = 0, 1, 2
STATE_NAMES = {STATE_IDLE: "idle", STATE_BUFFER: "buffer", STATE_PLAY: "play"}

RESET_HEADER, RESET_OVERRUN, RESET_UART, RESET_TIMEOUT, RESET_CONFIG, RESET_END, RESET_POWER = 1, 2, 3, 4, 5, 6, 7
RESET_NAMES = {1: "bad header", 2: "credit overrun", 3: "uart error", 4: "rx timeout", 5: "config rejected",
               6: "end of stream", 7: "power fail"}

POWER_OFF, POWER_ARMING, POWER_GOOD, POWER_FAIL = 0, 1, 2, 3
POWER_NAMES = {POWER_OFF: "off", POWER_ARMING: "arming", POWER_GOOD: "good", POWER_FAIL: "fail"}

EVENT_POWER = 1

RESETF_NAMES = {0x01: "pin", 0x02: "power-on", 0x04: "software", 0x08: "iwdg", 0x10: "wwdg", 0x20: "low-power"}

# ---- LED strip ----
STRIP_MAX_SEGMENTS = 4
STRIP_MODES = {"off": 0, "solid": 1, "breathe": 2, "rainbow": 3, "chase": 4, "blink": 5, "gradient": 6,
               "theater": 7, "twinkle": 8, "scanner": 9}
STRIP_MODE_NAMES = {v: k for k, v in STRIP_MODES.items()}
SEGF_REVERSE = 0x01
SEGF_MIRROR = 0x02

# ---- debug channel ----
VAR_U8, VAR_I8, VAR_U16, VAR_I16, VAR_U32, VAR_I32, VAR_F32, VAR_BOOL = range(8)
VAR_TYPE_NAMES = {VAR_U8: "u8", VAR_I8: "i8", VAR_U16: "u16", VAR_I16: "i16", VAR_U32: "u32", VAR_I32: "i32",
                  VAR_F32: "f32", VAR_BOOL: "bool"}
DEBUG_SEND_DESC = 0x01
LOG_LEVEL_NAMES = {0: "debug", 1: "info", 2: "warn", 3: "error"}

# ---- payload layouts (must match the packed structs in pi_link_protocol.h) ----
STREAM_START = struct.Struct("<HHHHBB")
STRIP_GLOBAL = struct.Struct("<BBBB")
STRIP_SEGMENT = struct.Struct("<BBHHBBBB3s3s")
DEBUG_CONFIG = struct.Struct("<HBB")
INFO = struct.Struct("<BBHIBBHHBBIHHHHHHHHBBHH")
ACK = struct.Struct("<HHHBBI")
STATUS = struct.Struct("<HHBB")
RESET = struct.Struct("<BHH")
EVENT = struct.Struct("<BBHI")
TASKS_HDR = struct.Struct("<BBHI")
TASK_ENTRY = struct.Struct("<12sHH")
LOG_HDR = struct.Struct("<BBHI")
VAR_DESC = struct.Struct("<BBBB")
VARS_HDR = struct.Struct("<BBHI")

for _s, _n in ((STREAM_START, 10), (STRIP_GLOBAL, 4), (STRIP_SEGMENT, 16), (DEBUG_CONFIG, 4), (INFO, 42),
               (ACK, 12), (STATUS, 6), (RESET, 5), (EVENT, 8), (TASKS_HDR, 8), (TASK_ENTRY, 16), (LOG_HDR, 8),
               (VAR_DESC, 4), (VARS_HDR, 8)):
    assert _s.size == _n, (_s.format, _s.size, _n)

INFO_FIELDS = ("proto", "state", "boot_id", "uptime_ms", "reset_flags", "power_state", "vin_mv", "max_packet",
               "side_max", "pwm_top", "rate_mhz", "matrix_leds", "strip_leds", "strip_crc", "rx_errors",
               "audio_underruns", "led_underruns", "cmd_count", "cpu_permille", "power_events", "vars_count",
               "vars_sig", "logs_dropped")


# ---- checksums ----
def _crc8_table():
    table = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if c & 0x80 else (c << 1) & 0xFF
        table.append(c)
    return bytes(table)


_CRC8 = _crc8_table()


def crc8(data, crc=0):
    for b in data:
        crc = _CRC8[crc ^ b]
    return crc


def crc16(data, crc=0xFFFF):
    """CRC-16/CCITT-FALSE (strip config check, same as the MCU)"""
    return binascii.crc_hqx(bytes(data), crc)


# ---- Pi -> MCU ----
def command(cmd_type, payload=b""):
    if len(payload) > CMD_MAX_PAYLOAD:
        raise ValueError(f"command payload too long ({len(payload)} > {CMD_MAX_PAYLOAD})")
    body = bytes((cmd_type, len(payload))) + bytes(payload)
    return CMD_SOF + body + bytes((crc8(body),))


def stream_start(packet_size, led_bytes, audio_samples, side_max):
    return command(CMD_STREAM_START,
                   STREAM_START.pack(STREAM_MAGIC, packet_size, led_bytes, audio_samples, side_max, 0))


def debug_config(period_ms, send_desc=False):
    return command(CMD_DEBUG, DEBUG_CONFIG.pack(period_ms, DEBUG_SEND_DESC if send_desc else 0, 0))


def packet_header(seq, flags, side_len):
    return PKT_HDR + struct.pack("<HBB", seq & 0xFFFF, flags, side_len)


# ---- MCU -> Pi ----
class MessageParser:
    """Byte stream -> (type, payload) messages. Resyncs on SOF + length + CRC."""

    def __init__(self):
        self.buf = bytearray()
        self.bad = 0  # frames dropped (CRC / framing)

    def feed(self, data):
        self.buf += data
        out = []
        buf = self.buf
        while True:
            i = buf.find(MSG_SOF)
            if i < 0:
                buf.clear()
                break
            if i:
                del buf[:i]
            if len(buf) < 3:
                break
            mtype, n = buf[1], buf[2]
            if mtype not in MSG_TYPES or n > MSG_MAX_PAYLOAD:
                del buf[:1]
                self.bad += 1
                continue
            if len(buf) < MSG_OVERHEAD + n:
                break
            if crc8(memoryview(buf)[1:3 + n]) == buf[3 + n]:
                out.append((mtype, bytes(buf[3:3 + n])))
                del buf[:MSG_OVERHEAD + n]
            else:
                del buf[:1]
                self.bad += 1
        return out


def decode_info(p):
    d = dict(zip(INFO_FIELDS, INFO.unpack_from(p)))
    d["state_name"] = STATE_NAMES.get(d["state"], "?")
    d["power_name"] = POWER_NAMES.get(d["power_state"], "?")
    d["reset_causes"] = [name for bit, name in RESETF_NAMES.items() if d["reset_flags"] & bit]
    d["rate_hz"] = d["rate_mhz"] / 1000.0
    return d


def decode_tasks(p):
    count, _, cpu, window = TASKS_HDR.unpack_from(p)
    tasks = []
    for i in range(count):
        off = TASKS_HDR.size + i * TASK_ENTRY.size
        if off + TASK_ENTRY.size > len(p):
            break
        name, free_words, cpu_pm = TASK_ENTRY.unpack_from(p, off)
        tasks.append({"name": name.split(b"\0", 1)[0].decode("ascii", "replace"),
                      "stack_free_bytes": free_words * 4, "cpu_percent": cpu_pm / 10.0})
    return {"cpu_percent": cpu / 10.0, "window_ms": window, "tasks": tasks}


_VAR_UNPACK = {VAR_U8: "<I", VAR_U16: "<I", VAR_U32: "<I", VAR_I8: "<i", VAR_I16: "<i", VAR_I32: "<i",
               VAR_F32: "<f", VAR_BOOL: "<I"}


def decode_var(var_type, raw4):
    v = struct.unpack(_VAR_UNPACK.get(var_type, "<I"), raw4)[0]
    if var_type == VAR_BOOL:
        return bool(v)
    if var_type == VAR_F32:
        return round(v, 6)
    return v
