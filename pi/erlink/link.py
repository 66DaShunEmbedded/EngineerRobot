"""
Serial port to the MCU (CH340, 2 Mbaud). Survives the adapter disappearing / reappearing (the MCU side
is switched by the referee relay), and accepts pyserial URLs such as socket://127.0.0.1:5555 for the
MCU simulator (python -m erlink.sim).
"""

import logging
import threading
import time

import serial

from . import protocol as P

log = logging.getLogger("erlink.link")


class SerialLink:
    def __init__(self, port, baud, on_message, on_state=None, fallback_ports=()):
        self.ports = [port, *[p for p in fallback_ports if p and p != port]]
        self.baud = baud
        self.on_message = on_message
        self.on_state = on_state or (lambda connected: None)
        self.ser = None
        self.port_in_use = None
        self.connected = False
        self.parser = P.MessageParser()
        self.write_lock = threading.Lock()
        self.alive = True
        self.rx_bytes = 0
        self.tx_bytes = 0
        self.last_rx = 0.0
        self.open_errors = 0
        self.thread = threading.Thread(target=self._run, name="link-rx", daemon=True)

    def start(self):
        self.thread.start()

    def close(self):
        self.alive = False
        self._drop()

    # ---- TX ----
    def write(self, data):
        """@return False if not connected / failed (the caller resyncs on the next INFO)"""
        ser = self.ser
        if ser is None:
            return False
        try:
            with self.write_lock:
                ser.write(data)
            self.tx_bytes += len(data)
            return True
        except (serial.SerialException, OSError) as e:
            log.warning("write failed: %s", e)
            self._drop()
            return False

    # ---- RX thread ----
    def _open(self):
        for port in self.ports:
            try:
                ser = serial.serial_for_url(port, do_not_open=True)
                ser.baudrate = self.baud
                ser.timeout = 0.05
                ser.write_timeout = 2
                if hasattr(ser, "dtr"):
                    try:  # keep DTR / RTS low: some boards wire them to reset / boot pins
                        ser.dtr = False
                        ser.rts = False
                    except (ValueError, serial.SerialException):
                        pass
                ser.open()
                try:
                    ser.set_low_latency_mode(True)  # Linux: wake the reader right away (credits are timing critical)
                except (AttributeError, NotImplementedError, ValueError, OSError):
                    pass
                ser.reset_input_buffer()
                self.ser, self.port_in_use = ser, port
                self.parser = P.MessageParser()
                log.info("opened %s @ %d baud", port, self.baud)
                return True
            except (serial.SerialException, OSError, ValueError) as e:
                self.open_errors += 1
                if self.open_errors in (1, 10) or self.open_errors % 60 == 0:
                    log.info("cannot open %s: %s", port, e)
        return False

    def _drop(self):
        ser, self.ser = self.ser, None
        if ser is not None:
            try:
                ser.close()
            except Exception:  # noqa: BLE001 - closing a vanished device may raise anything
                pass
        if self.connected:
            self.connected = False
            (log.warning if self.alive else log.info)("port closed")
            self.on_state(False)

    def _run(self):
        while self.alive:
            if self.ser is None:
                if not self._open():
                    time.sleep(1.0)
                    continue
                self.open_errors = 0
                self.connected = True
                self.on_state(True)
            try:
                ser = self.ser
                data = ser.read(max(1, ser.in_waiting)) if ser is not None else b""
            except (serial.SerialException, OSError, TypeError, AttributeError) as e:
                if self.alive:
                    log.warning("read failed: %s", e)
                self._drop()
                time.sleep(0.5)
                continue
            if not data:
                continue
            self.rx_bytes += len(data)
            self.last_rx = time.monotonic()
            for mtype, payload in self.parser.feed(data):
                try:
                    self.on_message(mtype, payload)
                except Exception:  # noqa: BLE001 - never let a handler kill the reader
                    log.exception("message handler failed (type %d)", mtype)
