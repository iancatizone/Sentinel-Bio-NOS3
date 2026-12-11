#!/usr/bin/env python3
"""NOS3 FlatSat ADCS device and bench-configuration TCP endpoints."""
import argparse
import json
from pathlib import Path
import socketserver
import threading
from time import monotonic

from devices import Scenario, Torquer


class Bench:
    def __init__(self, scenario):
        self.scenario = scenario
        self.torquer = Torquer()
        self.lock = threading.Lock()

    def watchdog(self):
        with self.lock:
            self.torquer.expire(monotonic())

    def device(self, line):
        command, *args = line.split()
        with self.lock:
            now = monotonic()
            self.torquer.expire(now)
            if command == "OFF" and not args:
                self.torquer.off(now)
                return "OFF"
            if command == "READ" and not args:
                quiet_ms = self.torquer.grant_read(now)
                values = (*self.scenario.sample(now), quiet_ms)
                return "READ " + " ".join(format(x, ".15g") for x in values)
            if command == "SET" and len(args) == 3:
                current = self.torquer.set(args, now, self.scenario.max_current_A)
                return "SET " + " ".join(format(x, ".9g") for x in current)
            raise ValueError("invalid device request")

    def admin(self, line):
        with self.lock:
            if line != "STATUS":
                self.scenario.patch(json.loads(line))
            status = {k: v for k,v in vars(self.scenario).items() if not k.startswith("_")}
            status.update(torquer_duty=self.torquer.duty,
                          torquer_current_A=self.torquer.current(self.scenario.max_current_A),
                          watchdog_trips=self.torquer.watchdog_trips)
            return json.dumps(status, allow_nan=False)


class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        self.request.settimeout(1)
        try:
            raw = self.rfile.readline(2049)
            if not raw or len(raw) > 2048 or not raw.endswith(b"\n"):
                return
            try:
                reply = self.server.process(raw.decode("ascii").strip())
            except (TypeError, ValueError, OverflowError) as error:
                reply = "ERR " + str(error)
            self.wfile.write((reply + "\n").encode("ascii", errors="replace"))
        except OSError:
            pass


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, address, process, watchdog=None):
        self.process, self.watchdog = process, watchdog
        super().__init__(address, Handler)

    def service_actions(self):
        if self.watchdog:
            self.watchdog()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="127.0.0.1")
    parser.add_argument("--config", type=Path)
    args = parser.parse_args()
    scenario = Scenario()
    if args.config:
        scenario.patch(json.loads(args.config.read_text()))
    bench = Bench(scenario)
    with Server((args.bind, 9201), bench.device, bench.watchdog) as device, \
         Server((args.bind, 9202), bench.admin) as admin:
        worker = threading.Thread(target=admin.serve_forever, daemon=True)
        worker.start()
        print("FlatSat ADCS devices ready (9201), bench configuration (9202)", flush=True)
        try:
            device.serve_forever(poll_interval=.025)
        except KeyboardInterrupt:
            pass
        finally:
            admin.shutdown()


if __name__ == "__main__":
    main()
