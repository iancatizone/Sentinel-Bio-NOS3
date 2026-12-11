#!/usr/bin/env python3
"""
flatsat payload simulator v0.1
- emits synthesized 'spectrometer' data when ON
- emits heartbeats when OFF
- exposes telemetry on port 9001
- accepts commands on port 9011 (ON / OFF / STATUS)
"""
import json
import math
import os
import random
import socket
import threading
import time

INTERVAL_SECONDS = 1.0
TELEMETRY_PORT = 9001
COMMAND_PORT = 9011
LOG_PATH = "/data/payload.log"

# -------- shared state --------

class PayloadState:
    def __init__(self):
        self.lock = threading.Lock()
        self.power = "OFF"
        self.sample_index = 0
        self.start_time = time.time()
        self.last_command = None

    def set_power(self, value):
        with self.lock:
            self.power = value

    def get_power(self):
        with self.lock:
            return self.power

state = PayloadState()

# -------- subscriber broadcast --------

subscribers = []
subscribers_lock = threading.Lock()

def telemetry_server():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", TELEMETRY_PORT))
    s.listen(5)
    print(f"[tlm] listening on port {TELEMETRY_PORT}", flush=True)
    while True:
        conn, addr = s.accept()
        print(f"[tlm] subscriber connected from {addr}", flush=True)
        with subscribers_lock:
            subscribers.append(conn)

def broadcast(packet_bytes):
    with subscribers_lock:
        dead = []
        for conn in subscribers:
            try:
                conn.sendall(packet_bytes)
            except Exception:
                dead.append(conn)
        for d in dead:
            subscribers.remove(d)
            try:
                d.close()
            except Exception:
                pass

# -------- command server --------

def handle_command(line):
    cmd = line.strip().upper()
    if cmd == "ON":
        state.set_power("ON")
        return "ACK: payload ON\n"
    if cmd == "OFF":
        state.set_power("OFF")
        return "ACK: payload OFF\n"
    if cmd == "STATUS":
        return f"STATUS: power={state.get_power()} samples={state.sample_index}\n"
    return f"ERR: unknown command '{cmd}'\n"

def command_server():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", COMMAND_PORT))
    s.listen(5)
    print(f"[cmd] listening on port {COMMAND_PORT}", flush=True)
    while True:
        conn, addr = s.accept()
        print(f"[cmd] client connected from {addr}", flush=True)
        try:
            f = conn.makefile("rwb", buffering=0)
            for raw in f:
                line = raw.decode("utf-8", errors="replace")
                if not line:
                    break
                response = handle_command(line)
                conn.sendall(response.encode("utf-8"))
                state.last_command = line.strip()
        except Exception as e:
            print(f"[cmd] error: {e}", flush=True)
        finally:
            try:
                conn.close()
            except Exception:
                pass

# -------- fake science data --------

def synth_spectrometer_sample(idx):
    """
    Pretend we're a spectrometer scanning across wavelengths.
    Returns (wavelength_nm, intensity_counts).
    """
    sweep = (math.sin(idx / 30.0) + 1.0) / 2.0
    wavelength_nm = 400.0 + sweep * 300.0
    feature = math.exp(-((wavelength_nm - 550.0) ** 2) / (2 * 25.0**2))
    intensity = 1000.0 * feature + random.gauss(50.0, 5.0)
    return round(wavelength_nm, 2), round(intensity, 1)

def collect_packet():
    power = state.get_power()
    pkt = {
        "timestamp_unix": time.time(),
        "subsystem": "payload_sim",
        "power": power,
        "sample_index": state.sample_index,
    }
    if power == "ON":
        wl, intensity = synth_spectrometer_sample(state.sample_index)
        pkt["data"] = {
            "wavelength_nm": wl,
            "intensity_counts": intensity,
        }
        state.sample_index += 1
    else:
        pkt["heartbeat"] = True
    return pkt

# -------- main --------

def main():
    os.makedirs(os.path.dirname(LOG_PATH), exist_ok=True)
    threading.Thread(target=telemetry_server, daemon=True).start()
    threading.Thread(target=command_server, daemon=True).start()
    with open(LOG_PATH, "a") as logf:
        while True:
            packet = collect_packet()
            line = json.dumps(packet) + "\n"
            print(line, end="", flush=True)
            logf.write(line)
            logf.flush()
            broadcast(line.encode("utf-8"))
            time.sleep(INTERVAL_SECONDS)

if __name__ == "__main__":
    main()