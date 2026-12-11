#!/usr/bin/env python3
"""flatsat-eps v0.1 — INA219 telemetry service for the FlatSat OBC.

Reads voltage and current from 3 INA219 sensors (one per rail).
Streams JSON telemetry on TCP port 9002.
Logs to /data/eps.log
"""

import json
import os
import socket
import sys
import threading
import time
from datetime import datetime, timezone
import fcntl

# ---- Configuration ---------------------------------------------------------

RAILS = {
    "3V3": (2, 0x40),  # HiLetgo,  silkscreen I2C0
    "5V":  (1, 0x40),  # HiLetgo,  silkscreen I2C1
    "12V": (3, 0x40),  # Adafruit, silkscreen I2C2
}

TELEMETRY_PORT = 9002
SAMPLE_INTERVAL_SEC = 1.0
LOG_PATH = "/data/eps.log"

# ---- INA219 register layer -------------------------------------------------

REG_CONFIG  = 0x00
REG_BUS_V   = 0x02
REG_CURRENT = 0x04
REG_CALIB   = 0x05

I2C_SLAVE = 0x0703
CAL_VALUE = 4096
CURRENT_LSB = 0.0001  # 100 microamps per bit (for 0.1 ohm shunt)


def _open_bus(bus_num):
    return os.open(f"/dev/i2c-{bus_num}", os.O_RDWR)


def _write_register(fd, addr, reg, value):
    fcntl.ioctl(fd, I2C_SLAVE, addr)
    high = (value >> 8) & 0xFF
    low = value & 0xFF
    os.write(fd, bytes([reg, high, low]))


def _read_register(fd, addr, reg):
    fcntl.ioctl(fd, I2C_SLAVE, addr)
    os.write(fd, bytes([reg]))
    raw = os.read(fd, 2)
    val = (raw[0] << 8) | raw[1]
    if val & 0x8000:
        val -= 0x10000
    return val


def read_rail(bus_num, addr):
    fd = _open_bus(bus_num)
    try:
        _write_register(fd, addr, REG_CALIB, CAL_VALUE)
        bus_raw = _read_register(fd, addr, REG_BUS_V)
        bus_v = (bus_raw >> 3) * 0.004
        cur_raw = _read_register(fd, addr, REG_CURRENT)
        cur_a = cur_raw * CURRENT_LSB
        pwr_w = bus_v * cur_a
        return {
            "voltage_v": round(bus_v, 4),
            "current_a": round(cur_a, 5),
            "power_w":   round(pwr_w, 5),
            "ok": True,
        }
    finally:
        os.close(fd)


def read_all_rails():
    out = {}
    for label, (bus, addr) in RAILS.items():
        try:
            out[label] = read_rail(bus, addr)
        except Exception as e:
            out[label] = {"voltage_v": None, "current_a": None, "power_w": None,
                          "ok": False, "error": str(e)}
    return out


# ---- TCP telemetry server --------------------------------------------------

# Latest snapshot, shared between the sampler thread and the TCP server.
_lock = threading.Lock()
_latest = {"timestamp": None, "rails": {}}


def sampler_loop():
    log_dir = os.path.dirname(LOG_PATH)
    os.makedirs(log_dir, exist_ok=True)
    while True:
        now_iso = datetime.now(timezone.utc).isoformat()
        rails = read_all_rails()
        # Total power: sum of measured rails (skip ones that errored)
        total_w = sum(r["power_w"] for r in rails.values()
                      if r.get("ok") and r.get("power_w") is not None)
        snapshot = {
            "subsystem": "eps",
            "timestamp": now_iso,
            "rails": rails,
            "total_power_w": round(total_w, 5),
        }
        with _lock:
            _latest.clear()
            _latest.update(snapshot)
        try:
            with open(LOG_PATH, "a") as f:
                f.write(json.dumps(snapshot) + "\n")
        except Exception as e:
            print(f"[eps] log write failed: {e}", file=sys.stderr)
        time.sleep(SAMPLE_INTERVAL_SEC)


def serve_client(conn):
    try:
        while True:
            with _lock:
                payload = json.dumps(dict(_latest)) + "\n"
            try:
                conn.sendall(payload.encode())
            except (BrokenPipeError, ConnectionResetError):
                return
            time.sleep(SAMPLE_INTERVAL_SEC)
    finally:
        try:
            conn.close()
        except Exception:
            pass


def main():
    print(f"[eps] flatsat-eps v0.1 starting", flush=True)
    print(f"[eps] sampling rails: {list(RAILS.keys())}", flush=True)
    print(f"[eps] telemetry on TCP {TELEMETRY_PORT}", flush=True)
    print(f"[eps] logging to {LOG_PATH}", flush=True)

    threading.Thread(target=sampler_loop, daemon=True).start()

    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", TELEMETRY_PORT))
    srv.listen(8)

    while True:
        conn, addr = srv.accept()
        print(f"[eps] client connected: {addr}", flush=True)
        threading.Thread(target=serve_client, args=(conn,), daemon=True).start()


if __name__ == "__main__":
    main()
