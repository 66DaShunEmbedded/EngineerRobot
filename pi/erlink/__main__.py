"""
python -m erlink [--config config.json] [--port /dev/ttyUSB0 | socket://127.0.0.1:5555] [--api-port 8765]

Runs the MCU link (stream, startup sound, strip, debug) and the HTTP API until SIGTERM / Ctrl+C.
"""

import argparse
import logging
import signal
import sys
import threading

from . import config as C
from .api import ApiServer
from .engine import Engine


def main(argv=None):
    ap = argparse.ArgumentParser(prog="erlink", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--config", help="config file (default: config.json in the install dir, if present)")
    ap.add_argument("--port", help="serial port or pyserial URL, overrides the config")
    ap.add_argument("--api-host", help="API bind address, overrides the config")
    ap.add_argument("--api-port", type=int, help="API port, overrides the config")
    ap.add_argument("--state", help="state file, overrides the config")
    ap.add_argument("--no-stream", action="store_true", help="do not stream (commands / debug only)")
    ap.add_argument("--log-level", default="INFO")
    args = ap.parse_args(argv)

    logging.basicConfig(level=args.log_level.upper(), format="%(asctime)s %(levelname)-7s %(name)s: %(message)s",
                        stream=sys.stdout)
    cfg = C.load(args.config)
    if args.port:
        cfg["serial"]["port"] = args.port
        cfg["serial"]["fallback_ports"] = []
    if args.api_host:
        cfg["api"]["host"] = args.api_host
    if args.api_port:
        cfg["api"]["port"] = args.api_port
    if args.state:
        cfg["state_file"] = args.state
    if args.no_stream:
        cfg["stream"]["enabled"] = False

    engine = Engine(cfg, C.State(cfg["state_file"]))
    api = ApiServer(engine, cfg["api"]["host"], int(cfg["api"]["port"]), cfg["api"].get("cors", True))
    done = threading.Event()

    def stop(signum, _frame):
        logging.getLogger("erlink").info("signal %d, stopping", signum)
        done.set()

    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGTERM, stop)
    engine.start()
    api.start()
    while not done.wait(0.5):
        pass
    engine.shutdown()
    api.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
